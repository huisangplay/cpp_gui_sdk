// embed_manifest.cpp — inject an application manifest into a Win32 PE
// executable's resource section.
//
// WHY THIS EXISTS
// ---------------
// The Windows SDK ships `mt.exe` for this job, but it is not part of a
// MinGW-w64 toolchain, and GNU `objcopy` cannot rewrite a PE resource
// DIRECTORY (it only copies sections verbatim, and the directory holds
// RVAs that must be recomputed when the section moves or grows).
//
// So the tool is written here: it parses the PE image, rebuilds the
// resource tree from scratch, and appends the new .rsrc section.
//
// WHAT IT DOES
// ------------
//   1. Parses the PE headers (DOS -> PE -> COFF -> optional -> sections).
//   2. Walks the existing resource directory and collects every leaf
//      (type / name / language -> raw bytes). Nothing is thrown away: the
//      icons, version info and string tables of an existing exe survive.
//   3. Replaces the RT_MANIFEST (type 24) / ID 1 leaf with the new
//      manifest, or adds it if the exe had none.
//   4. Rebuilds the whole .rsrc section with a freshly computed layout and
//      appends it to the file, updating the section header, the resource
//      data directory and SizeOfImage.
//
// USAGE
// -----
//   embed_manifest <exe> <manifest.xml> [resource-id]
//
//   resource-id defaults to 1, which is CREATEPROCESS_MANIFEST_RESOURCE_ID
//   — the id the Windows loader looks for. It is also the id MinGW's
//   default-manifest.o uses, so injecting at id 1 REPLACES that default
//   rather than adding a second, competing manifest.

#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cstdint>
#include <vector>
#include <string>
#include <algorithm>

#pragma pack(push, 1)
struct DosHeader {
    WORD e_magic; WORD e_cblkg; WORD e_cpah; WORD e_crlc; WORD e_cparh;
    WORD e_minalloc; WORD e_maxalloc; WORD e_ss; WORD e_sp; WORD e_csum;
    WORD e_ip; WORD e_cs; WORD e_lfarlc; WORD e_ovno; WORD e_res[4];
    WORD e_oemid; WORD e_oeminfo; WORD e_res2[10]; DWORD e_lfanew;
};
struct FileHeader {
    WORD Machine; WORD NumberOfSections; DWORD TimeDateStamp;
    DWORD PointerToSymbolTable; DWORD NumberOfSymbols;
    WORD SizeOfOptionalHeader; WORD Characteristics;
};
struct DataDirectory { DWORD VirtualAddress; DWORD Size; };
struct SectionHeader {
    char   Name[8];
    DWORD  VirtualSize;
    DWORD  VirtualAddress;
    DWORD  SizeOfRawData;
    DWORD  PointerToRawData;
    DWORD  PointerToRelocations;
    DWORD  PointerToLinenumbers;
    WORD   NumberOfRelocations;
    WORD   NumberOfLinenumbers;
    DWORD  Characteristics;
};
struct ResDir {
    DWORD Characteristics; DWORD TimeDateStamp;
    WORD  MajorVersion;    WORD MinorVersion;
    WORD  NumberOfNamedEntries; WORD NumberOfIdEntries;
};
struct ResDirEntry {
    DWORD Name;         // id, or 0x80000000 | offset-to-name-string
    DWORD OffsetToData; // 0x80000000 | offset-to-subdir, or RVA of data entry
};
struct ResDataEntry {
    DWORD OffsetToData; // RVA of the raw bytes
    DWORD Size;
    DWORD CodePage;
    DWORD Reserved;
};
#pragma pack(pop)

// The resource type for an application manifest.
//
// <windows.h> defines RT_MANIFEST as MAKEINTRESOURCE(24) in normal
// compilation (it is only a plain 24 under RC_INVOKED, i.e. inside a
// .rc script). The resource tree is keyed by the NUMERIC type, so the
// number is what belongs here.
static const DWORD kRtManifest = 24;

// ── helpers ────────────────────────────────────────────────────────────────
static DWORD rd32(const std::vector<uint8_t>& b, size_t off) {
    return (DWORD)b[off] | ((DWORD)b[off+1] << 8) |
           ((DWORD)b[off+2] << 16) | ((DWORD)b[off+3] << 24);
}
static WORD rd16(const std::vector<uint8_t>& b, size_t off) {
    return (WORD)((WORD)b[off] | ((WORD)b[off+1] << 8));
}
static void wr32(std::vector<uint8_t>& b, size_t off, DWORD v) {
    b[off]   = (uint8_t)(v & 0xFF);
    b[off+1] = (uint8_t)((v >> 8) & 0xFF);
    b[off+2] = (uint8_t)((v >> 16) & 0xFF);
    b[off+3] = (uint8_t)((v >> 24) & 0xFF);
}
static size_t alignUp(size_t v, size_t a) { return (v + a - 1) / a * a; }

static bool readFile(const char* path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize((size_t)(n < 0 ? 0 : n));
    size_t got = out.empty() ? 0 : fread(out.data(), 1, out.size(), f);
    fclose(f);
    return got == out.size();
}
static bool writeFile(const char* path, const std::vector<uint8_t>& in) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    size_t put = in.empty() ? 0 : fwrite(in.data(), 1, in.size(), f);
    fclose(f);
    return put == in.size();
}

// ── the resource tree ──────────────────────────────────────────────────────
//
// A resource is addressed by (type, name, language), where EACH of the three
// levels is either an integer id or a Unicode string. String keys are real:
// a bitmap declared as `PROBE_BMP BITMAP ...` in a .rc script is keyed by the
// name "PROBE_BMP", and FindResourceW(.., L"PROBE_BMP", ..) only finds it if
// the string survives the rebuild verbatim. So the key is carried as-is
// instead of being hashed into a fake integer.
struct ResName {
    bool         named = false;
    DWORD        id    = 0;
    std::wstring str;

    bool operator==(const ResName& o) const {
        if (named != o.named) return false;
        return named ? str == o.str : id == o.id;
    }
    // The PE spec requires a directory to list its NAMED entries first
    // (sorted by string), followed by its ID entries in ascending order.
    bool operator<(const ResName& o) const {
        if (named != o.named) return named;         // named entries first
        return named ? str < o.str : id < o.id;
    }
};

// A leaf: one blob of bytes addressed by (type, name, language).
struct Leaf {
    ResName type, name, lang;
    DWORD   codepage = 0;
    std::vector<uint8_t> data;
};
struct NameNode { ResName name; std::vector<Leaf> leaves; };
struct TypeNode { ResName type; std::vector<NameNode> names; };

// Insert a leaf into the tree, creating the intermediate nodes as needed.
static void insertLeaf(std::vector<TypeNode>& types, Leaf&& lf) {
    TypeNode* t = nullptr;
    for (auto& x : types) if (x.type == lf.type) { t = &x; break; }
    if (!t) { types.push_back(TypeNode{ lf.type, {} }); t = &types.back(); }

    NameNode* n = nullptr;
    for (auto& x : t->names) if (x.name == lf.name) { n = &x; break; }
    if (!n) { t->names.push_back(NameNode{ lf.name, {} }); n = &t->names.back(); }

    // Replace a leaf with the same (type, name, lang) — this is how the
    // new manifest overwrites the old one.
    for (auto& l : n->leaves) if (l.lang == lf.lang) { l = std::move(lf); return; }
    n->leaves.push_back(std::move(lf));
}

// Decode a ResDirEntry Name field: a raw id, or 0x80000000|offset of a
// length-prefixed UTF-16 string that lives inside the resource section.
static bool readName(const std::vector<uint8_t>& img, size_t secFileOff,
                     DWORD rawName, ResName& out) {
    if (!(rawName & 0x80000000)) {
        out.named = false;
        out.id    = rawName;
        return true;
    }
    const size_t np = secFileOff + (size_t)(rawName & 0x7FFFFFFF);
    if (np + 2 > img.size()) return false;
    const WORD len = rd16(img, np);
    if (np + 2 + (size_t)len * 2 > img.size()) return false;
    out.named = true;
    out.str.clear();
    out.str.reserve(len);
    for (WORD c = 0; c < len; ++c)
        out.str.push_back((wchar_t)rd16(img, np + 2 + (size_t)c * 2));
    return true;
}

// Walk the resource directory of an existing image and collect every leaf.
//
//   secFileOff — file offset of the .rsrc section
//   secRva     — virtual address of the .rsrc section
static void collectLeaves(const std::vector<uint8_t>& img,
                          size_t secFileOff, DWORD secRva,
                          DWORD dirOff, int depth,
                          const ResName& curType, const ResName& curName,
                          std::vector<Leaf>& out) {
    const size_t dirPos = secFileOff + dirOff;
    if (dirPos + sizeof(ResDir) > img.size()) return;
    const WORD nNamed = rd16(img, dirPos + 12);
    const WORD nId    = rd16(img, dirPos + 14);
    const WORD nEnt   = (WORD)(nNamed + nId);
    const size_t entPos = dirPos + sizeof(ResDir);
    if (nEnt == 0) return;
    if (entPos + (size_t)nEnt * sizeof(ResDirEntry) > img.size()) return;

    for (WORD i = 0; i < nEnt; ++i) {
        const size_t e = entPos + (size_t)i * sizeof(ResDirEntry);
        const DWORD rawName = rd32(img, e);
        const DWORD offset  = rd32(img, e + 4);

        ResName key;
        if (!readName(img, secFileOff, rawName, key)) continue;

        if (offset & 0x80000000) {
            collectLeaves(img, secFileOff, secRva, offset & 0x7FFFFFFF, depth + 1,
                          depth == 0 ? key : curType,
                          depth == 1 ? key : curName,
                          out);
        } else if (depth == 2) {
            // Leaf — the ResDataEntry lives at this offset RELATIVE TO THE
            // START OF THE RESOURCE SECTION, not at an image RVA. Only the
            // ResDataEntry's own OffsetToData is an RVA. Treating this one as
            // an RVA (and skipping anything below secRva) silently matched
            // nothing, so every existing resource was dropped and the rebuilt
            // section contained only the injected manifest.
            const size_t de = secFileOff + offset;
            if (de + sizeof(ResDataEntry) > img.size()) continue;
            const DWORD dataRva = rd32(img, de);
            const DWORD size    = rd32(img, de + 4);
            const DWORD cp      = rd32(img, de + 8);
            if (dataRva < secRva) continue;
            const size_t dp = secFileOff + (dataRva - secRva);
            if (dp > img.size() || (size_t)size > img.size() - dp) continue;
            Leaf lf;
            lf.type = curType; lf.name = curName; lf.lang = key;
            lf.codepage = cp;
            lf.data.assign(img.begin() + dp, img.begin() + dp + size);
            out.push_back(std::move(lf));
        }
    }
}

// ── rebuild the resource section ───────────────────────────────────────────
//
// The new section is laid out as:
//
//   [root dir][type dirs][name dirs][name strings][data entries][payload]
//
// The PE resource tree is EXACTLY three directory levels:
//
//   level 0 (the root)   : keys are resource TYPES   -> points at level 1
//   level 1              : keys are resource NAMES   -> points at level 2
//   level 2              : keys are LANGUAGES        -> points at a
//                          ResDataEntry (offset RELATIVE TO THE START OF
//                          THE RESOURCE SECTION, not an image RVA)
//
// Every directory's children are stored as a flat array of ResDirEntry, named
// entries first (sorted by string) then id entries (sorted by id), per the PE
// spec. Adding a fourth level produces something that parses as garbage and
// the loader rejects the whole image as "not a valid Win32 application".
//
// The RESOURCE TREE ITSELF carries the payload (Leaf::data), so nothing here
// holds a pointer into it — a std::vector relocation would dangle.
struct LangSlot {
    ResName lang;
    size_t  dataEntryOff = 0;  // offset of this leaf's ResDataEntry
    size_t  payloadOff   = 0;  // offset of the raw bytes
    size_t  strOff       = 0;  // name string, if `lang` is named
};
struct NameSlot {
    ResName name;
    size_t  nameDirOff = 0;
    size_t  strOff     = 0;    // name string, if `name` is named
    std::vector<LangSlot> langs;
    const NameNode* node = nullptr;
};
struct TypeSlot {
    ResName type;
    size_t  typeDirOff = 0;
    size_t  strOff     = 0;
    std::vector<NameSlot> names;
};

// Size in bytes of a directory holding n children.
static size_t dirBytes(size_t n) {
    return sizeof(ResDir) + sizeof(ResDirEntry) * n;
}
// Size in bytes of a length-prefixed UTF-16 string.
static size_t nameStrBytes(const std::wstring& s) {
    return 2 + s.size() * 2;
}
// The Name field a directory entry stores for `key`.
static DWORD nameField(const ResName& key, size_t strOff) {
    return key.named ? (0x80000000u | (DWORD)strOff) : key.id;
}

static std::vector<uint8_t> buildResourceSection(std::vector<TypeNode>& types,
                                                  DWORD secRva) {
    // Canonical order, so the rebuilt section is byte-stable and a second
    // injection pass over the same image is a no-op.
    std::sort(types.begin(), types.end(),
              [](const TypeNode& a, const TypeNode& b) { return a.type < b.type; });
    for (auto& t : types) {
        std::sort(t.names.begin(), t.names.end(),
                  [](const NameNode& a, const NameNode& b) { return a.name < b.name; });
        for (auto& n : t.names)
            std::sort(n.leaves.begin(), n.leaves.end(),
                      [](const Leaf& a, const Leaf& b) { return a.lang < b.lang; });
    }

    // Mirror the tree into slots that carry the computed offsets.
    std::vector<TypeSlot> tslots;
    tslots.reserve(types.size());
    for (auto& t : types) {
        TypeSlot ts;
        ts.type = t.type;
        for (auto& n : t.names) {
            NameSlot ns;
            ns.name = n.name;
            ns.node = &n;
            ns.langs.reserve(n.leaves.size());
            for (auto& l : n.leaves) {
                LangSlot ls;
                ls.lang = l.lang;
                ns.langs.push_back(std::move(ls));
            }
            ts.names.push_back(std::move(ns));
        }
        tslots.push_back(std::move(ts));
    }

    // Pass 1 — assign every offset. Sizes never depend on offsets, so a
    // single sizing pass is enough.
    size_t cur = 0;
    cur += dirBytes(tslots.size());                       // root (type level)
    for (auto& ts : tslots) {
        ts.typeDirOff = cur;
        cur += dirBytes(ts.names.size());                 // name level
    }
    for (auto& ts : tslots)
        for (auto& ns : ts.names) {
            ns.nameDirOff = cur;
            cur += dirBytes(ns.langs.size());             // language level
        }
    // Name strings, then the data entries, then the payloads.
    for (auto& ts : tslots) {
        if (!ts.type.named) continue;
        ts.strOff = cur;
        cur += nameStrBytes(ts.type.str);
    }
    for (auto& ts : tslots)
        for (auto& ns : ts.names) {
            if (!ns.name.named) continue;
            ns.strOff = cur;
            cur += nameStrBytes(ns.name.str);
        }
    for (auto& ts : tslots)
        for (auto& ns : ts.names)
            for (auto& ls : ns.langs) {
                if (!ls.lang.named) continue;
                ls.strOff = cur;
                cur += nameStrBytes(ls.lang.str);
            }
    for (auto& ts : tslots)
        for (auto& ns : ts.names)
            for (auto& ls : ns.langs) {
                ls.dataEntryOff = cur;
                cur += sizeof(ResDataEntry);
            }
    for (auto& ts : tslots)
        for (auto& ns : ts.names)
            for (size_t i = 0; i < ns.langs.size(); ++i) {
                cur = alignUp(cur, 8);
                ns.langs[i].payloadOff = cur;
                cur += ns.node->leaves[i].data.size();
            }

    std::vector<uint8_t> buf(cur, 0);

    auto writeDir = [&](size_t dirOff, size_t nNamed, size_t nId) {
        ResDir d{};
        d.NumberOfNamedEntries = (WORD)nNamed;
        d.NumberOfIdEntries    = (WORD)nId;
        memcpy(buf.data() + dirOff, &d, sizeof(d));
    };
    auto writeEntry = [&](size_t dirOff, size_t idx, DWORD name, DWORD off) {
        ResDirEntry e{};
        e.Name = name;
        e.OffsetToData = off;
        memcpy(buf.data() + dirOff + sizeof(ResDir) + idx * sizeof(ResDirEntry),
               &e, sizeof(e));
    };
    auto writeNameStr = [&](size_t off, const std::wstring& s) {
        if (!off) return;
        const WORD len = (WORD)s.size();
        buf[off]     = (uint8_t)(len & 0xFF);
        buf[off + 1] = (uint8_t)((len >> 8) & 0xFF);
        for (size_t i = 0; i < s.size(); ++i) {
            const WORD c = (WORD)s[i];
            buf[off + 2 + i * 2]     = (uint8_t)(c & 0xFF);
            buf[off + 2 + i * 2 + 1] = (uint8_t)((c >> 8) & 0xFF);
        }
    };
    auto countNamed = [](size_t n, auto&& isNamed) {
        size_t c = 0;
        for (size_t i = 0; i < n; ++i) if (isNamed(i)) ++c;
        return c;
    };

    // Pass 2 — write the three directory levels.
    //
    // Each level points at the NEXT level down. A type/name entry's
    // OffsetToData is 0x80000000 | <offset of the child directory>; a
    // LANGUAGE entry points DIRECTLY at its ResDataEntry, whose offset is
    // RELATIVE TO THE START OF THE RESOURCE SECTION, not an image RVA.
    // (Only the ResDataEntry's own OffsetToData is an RVA.) Getting either
    // wrong makes the loader drop every resource in the image.
    const size_t nNamedType = countNamed(tslots.size(),
        [&](size_t i) { return tslots[i].type.named; });
    writeDir(0, nNamedType, tslots.size() - nNamedType);
    for (size_t i = 0; i < tslots.size(); ++i) {
        auto& ts = tslots[i];
        writeEntry(0, i, nameField(ts.type, ts.strOff),
                   0x80000000u | (DWORD)ts.typeDirOff);
        writeNameStr(ts.strOff, ts.type.str);
    }

    for (auto& ts : tslots) {
        const size_t nNamedName = countNamed(ts.names.size(),
            [&](size_t i) { return ts.names[i].name.named; });
        writeDir(ts.typeDirOff, nNamedName, ts.names.size() - nNamedName);
        for (size_t i = 0; i < ts.names.size(); ++i) {
            auto& ns = ts.names[i];
            writeEntry(ts.typeDirOff, i, nameField(ns.name, ns.strOff),
                       0x80000000u | (DWORD)ns.nameDirOff);
            writeNameStr(ns.strOff, ns.name.str);
        }
    }

    for (auto& ts : tslots)
        for (auto& ns : ts.names) {
            const size_t nNamedLang = countNamed(ns.langs.size(),
                [&](size_t i) { return ns.langs[i].lang.named; });
            writeDir(ns.nameDirOff, nNamedLang, ns.langs.size() - nNamedLang);
            for (size_t i = 0; i < ns.langs.size(); ++i) {
                auto& ls = ns.langs[i];
                writeEntry(ns.nameDirOff, i, nameField(ls.lang, ls.strOff),
                           (DWORD)ls.dataEntryOff);
                writeNameStr(ls.strOff, ls.lang.str);
            }
        }

    // Pass 3 — write the data entries and copy the payloads.
    for (auto& ts : tslots)
        for (auto& ns : ts.names)
            for (size_t i = 0; i < ns.langs.size(); ++i) {
                auto& ls = ns.langs[i];
                const Leaf& lf = ns.node->leaves[i];
                ResDataEntry de{};
                de.OffsetToData = secRva + (DWORD)ls.payloadOff;
                de.Size         = (DWORD)lf.data.size();
                de.CodePage     = lf.codepage;
                memcpy(buf.data() + ls.dataEntryOff, &de, sizeof(de));
                if (!lf.data.empty())
                    memcpy(buf.data() + ls.payloadOff, lf.data.data(),
                           lf.data.size());
            }
    return buf;
}

// ── main ───────────────────────────────────────────────────────────────────
int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr,
                "usage: embed_manifest <exe> <manifest.xml> [resource-id]\n"
                "  embeds the manifest into the exe's resource section\n");
        return 2;
    }
    const char* exePath = argv[1];
    const char* mftPath = argv[2];
    const DWORD resId = (argc >= 4) ? (DWORD)atoi(argv[3]) : 1u;

    std::vector<uint8_t> img;
    if (!readFile(exePath, img)) {
        fprintf(stderr, "error: cannot read '%s'\n", exePath);
        return 1;
    }
    if (img.size() < sizeof(DosHeader) + 4) {
        fprintf(stderr, "error: '%s' is too small to be a PE file\n", exePath);
        return 1;
    }
    if (rd16(img, 0) != 0x5A4D) {   // 'MZ'
        fprintf(stderr, "error: '%s' is not a PE file (no MZ header)\n", exePath);
        return 1;
    }

    // ── locate the PE headers ──────────────────────────────────────────────
    const size_t peOff = rd32(img, sizeof(DosHeader) - 4);
    if (peOff + 4 + sizeof(FileHeader) > img.size() ||
        rd32(img, peOff) != 0x00004550) {   // 'PE\0\0'
        fprintf(stderr, "error: '%s' has no PE signature\n", exePath);
        return 1;
    }
    const size_t coffOff = peOff + 4;
    const WORD numSections  = rd16(img, coffOff + 2);
    const WORD optHdrSize   = rd16(img, coffOff + 16);
    const size_t optOff     = coffOff + sizeof(FileHeader);
    const WORD magic        = rd16(img, optOff);
    if (magic != 0x20B) {   // PE32+
        fprintf(stderr, "error: only PE32+ (64-bit) images are supported\n");
        return 1;
    }
    // Data directories start at optOff + 112 for PE32+; the resource
    // directory is index 2.
    const size_t ddOff = optOff + 112;
    const size_t rsrcDDOff = ddOff + 2 * sizeof(DataDirectory);

    const size_t secOff = optOff + optHdrSize;
    const size_t numSecs = numSections;

    // ── find the existing .rsrc section (if any) ───────────────────────────
    long rsrcIdx = -1;
    for (size_t i = 0; i < numSecs; ++i) {
        const size_t sh = secOff + i * sizeof(SectionHeader);
        if (sh + sizeof(SectionHeader) > img.size()) break;
        if (memcmp(img.data() + sh, ".rsrc", 5) == 0) { rsrcIdx = (long)i; break; }
    }

    std::vector<Leaf> leaves;
    if (rsrcIdx >= 0) {
        const size_t sh = secOff + (size_t)rsrcIdx * sizeof(SectionHeader);
        const DWORD secRva     = rd32(img, sh + 12);
        const DWORD secRawSize = rd32(img, sh + 16);
        const DWORD secRawPtr  = rd32(img, sh + 20);
        const DWORD rsrcRva    = rd32(img, rsrcDDOff);
        const DWORD rsrcSize   = rd32(img, rsrcDDOff + 4);
        if (rsrcRva && rsrcSize && rsrcRva >= secRva &&
            (size_t)(rsrcRva - secRva) + rsrcSize <= (size_t)secRawSize) {
            ResName none;
            collectLeaves(img, secRawPtr, secRva, rsrcRva - secRva, 0,
                          none, none, leaves);
        }
    }

    // ── read the new manifest ──────────────────────────────────────────────
    std::vector<uint8_t> mft;
    if (!readFile(mftPath, mft)) {
        fprintf(stderr, "error: cannot read manifest '%s'\n", mftPath);
        return 1;
    }
    // A manifest is stored as UTF-8 text; strip a UTF-8 BOM if present
    // because the XML parser in the loader is strict about it.
    if (mft.size() >= 3 && mft[0] == 0xEF && mft[1] == 0xBB && mft[2] == 0xBF)
        mft.erase(mft.begin(), mft.begin() + 3);

    // ── merge: drop the old manifest, add the new one ──────────────────────
    // Only the RT_MANIFEST type is replaced. Everything else — bitmaps under
    // NAMED keys, icons, version info, string tables — is carried over
    // verbatim, which is the whole point of collecting the tree first.
    ResName rtManifest;
    rtManifest.id = kRtManifest;

    std::vector<TypeNode> types;
    for (auto& lf : leaves) {
        if (lf.type == rtManifest) continue;   // replaced below
        insertLeaf(types, std::move(lf));
    }
    {
        Leaf m;
        m.type = rtManifest;
        m.name.id = resId;
        m.lang.id = 0x0409;      // en-US
        m.codepage = 1252;
        m.data = std::move(mft);
        insertLeaf(types, std::move(m));
    }

    // ── place the new section ──────────────────────────────────────────────
    // The rebuilt bytes are appended to the end of the file, so no other
    // section's raw offsets have to be fixed up.
    const size_t fileAlign = 0x200;

    if (rsrcIdx < 0) {
        // No .rsrc section at all — we would have to grow the section table,
        // which shifts the headers. Report it rather than corrupt the image.
        fprintf(stderr, "error: '%s' has no .rsrc section; "
                        "rebuild it with the manifest linked in instead\n", exePath);
        return 1;
    }
    const size_t sh = secOff + (size_t)rsrcIdx * sizeof(SectionHeader);
    const DWORD oldRva = rd32(img, sh + 12);

    // The rebuilt tree must live at the section's EXISTING virtual address:
    // the section header slot is reused, and moving the RVA would collide
    // with whichever section follows. So the payload RVAs are computed
    // against oldRva.
    std::vector<uint8_t> sec = buildResourceSection(types, oldRva);

    // The new tree must fit in the virtual space the section already owns,
    // which is bounded by the next section in address order (or the end of
    // the image). Growing past it would make two sections alias the same
    // pages — the loader would map whichever it processed last, and the
    // process would fault at startup.
    DWORD nextRva = 0;
    for (size_t i = 0; i < numSecs; ++i) {
        const size_t o = secOff + i * sizeof(SectionHeader);
        if (o + sizeof(SectionHeader) > img.size()) break;
        const DWORD va = rd32(img, o + 12);
        if (va > oldRva && (nextRva == 0 || va < nextRva)) nextRva = va;
    }
    const size_t availVirt = nextRva ? (size_t)(nextRva - oldRva) : (size_t)-1;

    if (sec.size() > availVirt) {
        fprintf(stderr,
                "error: rebuilt .rsrc needs %zu bytes but only %zu are "
                "available before the next section at 0x%lx\n",
                sec.size(), availVirt, (unsigned long)nextRva);
        return 1;
    }

    // Pad to the file alignment. VirtualSize stays the UNPADDED size so the
    // loader does not think the file padding is real data.
    const size_t virtSizeUnpadded = sec.size();
    const size_t rawSize = alignUp(sec.size(), fileAlign);
    sec.resize(rawSize, 0);

    // ── splice it into the file ────────────────────────────────────────────
    //
    // Where the appended bytes go matters more than it looks:
    //
    //   * They CANNOT simply go at the end of the file on every run, because
    //     re-injecting over an already-injected binary would append another
    //     full copy of the section each time and the file would grow without
    //     bound.
    //   * They also must not be placed by truncating to "the end of the last
    //     section" — a MinGW link puts the COFF SYMBOL TABLE *after* the last
    //     section's raw data, and the COFF header keeps an absolute
    //     PointerToSymbolTable to it. Cutting there leaves that pointer
    //     dangling past EOF and every PE tool (objdump included) rejects the
    //     file as "file format not recognized".
    //
    // So: reclaim space ONLY when the current .rsrc is the tail of the file,
    // which is exactly the shape this tool leaves behind. Anything else in
    // between — symbol tables, string tables, debug blobs — is preserved.
    const size_t rsrcRawPtr  = rd32(img, sh + 20);
    const size_t rsrcRawSize = rd32(img, sh + 16);
    const size_t rsrcRawEnd  = alignUp(rsrcRawPtr + rsrcRawSize, fileAlign);

    size_t spliceAt;
    std::vector<uint8_t> out;
    if (rsrcRawEnd >= img.size()) {
        // The old section is a file suffix (our own previous output): drop it
        // and write the rebuilt one in its place.
        spliceAt = rsrcRawPtr;
        out.assign(img.begin(), img.begin() + spliceAt);
    } else {
        // Real trailing data follows the section; keep all of it.
        spliceAt = alignUp(img.size(), fileAlign);
        out = img;
    }
    out.resize(spliceAt, 0);
    out.insert(out.end(), sec.begin(), sec.end());

    // VirtualSize is the size of the section's data in memory; SizeOfRawData
    // is the padded size on disk.
    wr32(out, sh + 8,  (DWORD)virtSizeUnpadded);  // VirtualSize
    wr32(out, sh + 16, (DWORD)rawSize);           // SizeOfRawData
    wr32(out, sh + 20, (DWORD)spliceAt);          // PointerToRawData

    // The resource data directory must point at the section's resource
    // tree, which is at the START of the section.
    wr32(out, rsrcDDOff,     oldRva);
    wr32(out, rsrcDDOff + 4, (DWORD)virtSizeUnpadded);

    if (!writeFile(exePath, out)) {
        fprintf(stderr, "error: cannot write '%s'\n", exePath);
        return 1;
    }

    printf("embedded manifest into %s\n", exePath);
    printf("  resource bytes : %zu (raw %zu)\n", virtSizeUnpadded, rawSize);
    printf("  resource id    : %u\n", (unsigned)resId);
    printf("  raw offset     : 0x%zx\n", spliceAt);
    return 0;
}
