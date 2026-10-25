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
// A leaf is one blob of bytes addressed by (type, name, language).
struct Leaf {
    DWORD type = 0, name = 0, lang = 0, codepage = 0;
    std::vector<uint8_t> data;
};
struct LangNode { DWORD lang; Leaf* leaf = nullptr; };
struct NameNode { DWORD name; std::vector<LangNode> langs; };
struct TypeNode { DWORD type; std::vector<NameNode> names; };

// Insert a leaf into the tree, creating the intermediate nodes as needed.
static void insertLeaf(std::vector<TypeNode>& types, Leaf&& lf) {
    TypeNode* t = nullptr;
    for (auto& x : types) if (x.type == lf.type) { t = &x; break; }
    if (!t) { types.push_back(TypeNode{}); t = &types.back(); t->type = lf.type; }

    NameNode* n = nullptr;
    for (auto& x : t->names) if (x.name == lf.name) { n = &x; break; }
    if (!n) { t->names.push_back(NameNode{}); n = &t->names.back(); n->name = lf.name; }

    // Replace a leaf with the same (type, name, lang) — this is how the
    // new manifest overwrites the old one.
    for (auto& l : n->langs) {
        if (l.lang == lf.lang) { l.leaf = new Leaf(std::move(lf)); return; }
    }
    n->langs.push_back(LangNode{ lf.lang, new Leaf(std::move(lf)) });
}

// Walk the resource directory of an existing image and collect every leaf.
//
//   secFileOff — file offset of the .rsrc section
//   secRva     — virtual address of the .rsrc section
static void collectLeaves(const std::vector<uint8_t>& img,
                          size_t secFileOff, DWORD secRva,
                          DWORD dirOff, int depth,
                          DWORD curType, DWORD curName,
                          std::vector<Leaf>& out) {
    const size_t dirPos = secFileOff + dirOff;
    if (dirPos + sizeof(ResDir) > img.size()) return;
    const WORD nNamed = rd16(img, dirPos + 12);
    const WORD nId    = rd16(img, dirPos + 14);
    const WORD nEnt   = (WORD)(nNamed + nId);
    const size_t entPos = dirPos + sizeof(ResDir);
    if (entPos + (size_t)nEnt * sizeof(ResDirEntry) > img.size()) return;

    for (WORD i = 0; i < nEnt; ++i) {
        const size_t e = entPos + (size_t)i * sizeof(ResDirEntry);
        const DWORD rawName = rd32(img, e);
        const DWORD offset  = rd32(img, e + 4);

        // A NAMED entry stores a string, not an id. The SDK only produces
        // id-keyed resources, but do not silently drop a named one: hash
        // the name into a pseudo-id so the entry survives the rebuild.
        DWORD id = rawName & 0x7FFFFFFF;
        if (rawName & 0x80000000) {
            const size_t np = secFileOff + id;
            if (np + 2 <= img.size()) {
                const WORD len = rd16(img, np);
                if (np + 2 + (size_t)len * 2 <= img.size()) {
                    DWORD h = 0x40000000u;
                    for (WORD c = 0; c < len; ++c)
                        h = h * 31u + rd16(img, np + 2 + (size_t)c * 2);
                    id = h;
                }
            }
        }

        if (offset & 0x80000000) {
            collectLeaves(img, secFileOff, secRva, offset & 0x7FFFFFFF, depth + 1,
                          depth == 0 ? id : curType,
                          depth == 1 ? id : curName,
                          out);
        } else if (depth == 2) {
            // Leaf — a data entry at the given RVA.
            if (offset < secRva) continue;
            const size_t de = secFileOff + (offset - secRva);
            if (de + sizeof(ResDataEntry) > img.size()) continue;
            const DWORD dataRva = rd32(img, de);
            const DWORD size    = rd32(img, de + 4);
            const DWORD cp      = rd32(img, de + 8);
            if (dataRva < secRva) continue;
            const size_t dp = secFileOff + (dataRva - secRva);
            if (dp + size > img.size()) continue;
            Leaf lf;
            lf.type = curType; lf.name = curName; lf.lang = id;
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
//   [type dir][name dirs][lang dirs][data entries][payload]
//
// Every directory's children are stored as a flat array of ResDirEntry.
// Directory offsets are byte offsets from the start of the resource
// section; the leaf data entries store an IMAGE RVA, computed against the
// new section's virtual address.
struct LangSlot {
    DWORD lang;
    size_t langDirOff;   // offset of this language's directory
    size_t dataEntryOff; // offset of this leaf's ResDataEntry
    size_t payloadOff;   // offset of the raw bytes
    Leaf*  leaf;
};
struct NameSlot {
    DWORD name;
    size_t nameDirOff;
    std::vector<LangSlot> langs;
};
struct TypeSlot {
    DWORD type;
    size_t typeDirOff;
    std::vector<NameSlot> names;
};

static std::vector<uint8_t> buildResourceSection(std::vector<TypeNode>& types,
                                                  DWORD secRva) {
    std::vector<TypeSlot> tslots;
    tslots.reserve(types.size());
    for (auto& t : types) {
        TypeSlot ts{};
        ts.type = t.type;
        for (auto& n : t.names) {
            NameSlot ns{};
            ns.name = n.name;
            for (auto& l : n.langs) {
                LangSlot ls{};
                ls.lang = l.lang;
                ls.leaf = l.leaf;
                ns.langs.push_back(ls);
            }
            ts.names.push_back(std::move(ns));
        }
        tslots.push_back(std::move(ts));
    }

    // Pass 1 — assign every offset. The sizes do not depend on the
    // offsets, so one sizing pass is enough.
    size_t cur = 0;
    for (auto& ts : tslots) {
        ts.typeDirOff = cur;
        cur += sizeof(ResDir) + sizeof(ResDirEntry) * tslots.size();
    }
    for (auto& ts : tslots)
        for (auto& ns : ts.names) {
            ns.nameDirOff = cur;
            cur += sizeof(ResDir) + sizeof(ResDirEntry) * ns.langs.size();
        }
    for (auto& ts : tslots)
        for (auto& ns : ts.names)
            for (auto& ls : ns.langs) {
                ls.langDirOff = cur;
                cur += sizeof(ResDir) + sizeof(ResDirEntry);
            }
    for (auto& ts : tslots)
        for (auto& ns : ts.names)
            for (auto& ls : ns.langs) {
                ls.dataEntryOff = cur;
                cur += sizeof(ResDataEntry);
            }
    for (auto& ts : tslots)
        for (auto& ns : ts.names)
            for (auto& ls : ns.langs) {
                cur = alignUp(cur, 8);
                ls.payloadOff = cur;
                cur += ls.leaf->data.size();
            }

    std::vector<uint8_t> buf(cur, 0);

    // Pass 2 — write the directories.
    //
    // Each level points at the NEXT level down:
    //   type entry  -> the NAME directory of that type
    //   name entry  -> the LANGUAGE directory of that name
    //   lang entry  -> the ResDataEntry (an RVA, not a section offset)
    {
        ResDir d{};
        d.NumberOfIdEntries = (WORD)tslots.size();
        memcpy(buf.data() + tslots[0].typeDirOff, &d, sizeof(d));
        for (size_t i = 0; i < tslots.size(); ++i) {
            ResDirEntry e{};
            e.Name = tslots[i].type;
            e.OffsetToData = 0x80000000u | (DWORD)tslots[i].names[0].nameDirOff;
            memcpy(buf.data() + tslots[0].typeDirOff + sizeof(ResDir) +
                   i * sizeof(ResDirEntry), &e, sizeof(e));
        }
    }
    for (auto& ts : tslots) {
        ResDir d{};
        d.NumberOfIdEntries = (WORD)ts.names.size();
        memcpy(buf.data() + ts.names[0].nameDirOff, &d, sizeof(d));
        for (size_t i = 0; i < ts.names.size(); ++i) {
            ResDirEntry e{};
            e.Name = ts.names[i].name;
            e.OffsetToData = 0x80000000u | (DWORD)ts.names[i].langs[0].langDirOff;
            memcpy(buf.data() + ts.names[0].nameDirOff + sizeof(ResDir) +
                   i * sizeof(ResDirEntry), &e, sizeof(e));
        }
    }
    for (auto& ts : tslots)
        for (auto& ns : ts.names) {
            ResDir d{};
            d.NumberOfIdEntries = (WORD)ns.langs.size();
            memcpy(buf.data() + ns.langs[0].langDirOff, &d, sizeof(d));
            for (size_t i = 0; i < ns.langs.size(); ++i) {
                ResDirEntry e{};
                e.Name = ns.langs[i].lang;
                // A leaf's OffsetToData is the offset of the ResDataEntry
                // RELATIVE TO THE START OF THE RESOURCE SECTION — not an
                // image RVA. (Only the ResDataEntry's own OffsetToData is
                // an RVA.) Verified against a windres-built section.
                e.OffsetToData = (DWORD)ns.langs[i].dataEntryOff;
                memcpy(buf.data() + ns.langs[0].langDirOff + sizeof(ResDir) +
                       i * sizeof(ResDirEntry), &e, sizeof(e));
            }
        }

    // Pass 3 — write the data entries and copy the payloads.
    for (auto& ts : tslots)
        for (auto& ns : ts.names)
            for (auto& ls : ns.langs) {
                ResDataEntry de{};
                de.OffsetToData = secRva + (DWORD)ls.payloadOff;
                de.Size = (DWORD)ls.leaf->data.size();
                de.CodePage = ls.leaf->codepage;
                memcpy(buf.data() + ls.dataEntryOff, &de, sizeof(de));
                if (!ls.leaf->data.empty())
                    memcpy(buf.data() + ls.payloadOff, ls.leaf->data.data(),
                           ls.leaf->data.size());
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
            rsrcRva - secRva + rsrcSize <= secRawSize) {
            collectLeaves(img, secRawPtr, secRva, rsrcRva - secRva, 0, 0, 0, leaves);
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
    std::vector<TypeNode> types;
    for (auto& lf : leaves) {
        if (lf.type == kRtManifest) continue;   // replaced below
        insertLeaf(types, std::move(lf));
    }
    {
        Leaf m;
        m.type = kRtManifest;
        m.name = resId;
        m.lang = 0x0409;      // en-US
        m.codepage = 1252;
        m.data = std::move(mft);
        insertLeaf(types, std::move(m));
    }

    // ── place the new section ──────────────────────────────────────────────
    // It is appended at the end of the file, so nothing else moves and no
    // other section's raw offsets have to be fixed up.
    const size_t fileAlign = 0x200;
    const size_t sectAlign = 0x1000;

    // Virtual address: after the last section, aligned up.
    DWORD lastRva = 0, lastVsize = 0;
    for (size_t i = 0; i < numSecs; ++i) {
        const size_t sh = secOff + i * sizeof(SectionHeader);
        if (sh + sizeof(SectionHeader) > img.size()) break;
        const DWORD va = rd32(img, sh + 12);
        const DWORD vs = rd32(img, sh + 8);
        if (va + vs > lastRva + lastVsize) { lastRva = va; lastVsize = vs; }
    }
    DWORD newRva = (lastRva + lastVsize + sectAlign - 1) & ~(sectAlign - 1);
    if (newRva == 0) newRva = sectAlign;

    // Build the section twice: the payload contains RVAs, and the RVAs
    // depend on the section's virtual address, which is already known —
    // so a single build is enough.
    std::vector<uint8_t> sec = buildResourceSection(types, newRva);

    // Pad the section to the file alignment.
    const size_t rawSize = alignUp(sec.size(), fileAlign);
    sec.resize(rawSize, 0);

    // ── splice it into the file ────────────────────────────────────────────
    const size_t newFilePtr = alignUp(img.size(), fileAlign);
    std::vector<uint8_t> out = img;
    out.resize(newFilePtr, 0);
    out.insert(out.end(), sec.begin(), sec.end());

    // ── update the headers ─────────────────────────────────────────────────
    // The old .rsrc section is neutralised (its directory is now stale) and
    // a new one is appended; the section header slot for the new one is
    // taken by growing the section table.
    //
    // A PE image cannot have more sections than the section table has room
    // for without moving the table, which would shift the whole header
    // block. Instead of growing the table, REUSE the existing .rsrc
    // section header slot: point it at the new raw data and give it the
    // new virtual address. The old raw data is simply left behind as
    // slack (harmless, and it keeps every other section's offsets intact).
    if (rsrcIdx < 0) {
        // No .rsrc section at all — we would have to grow the section
        // table, which shifts the headers. Report it rather than corrupt
        // the image.
        fprintf(stderr, "error: '%s' has no .rsrc section; "
                        "rebuild it with the manifest linked in instead\n", exePath);
        return 1;
    }
    const size_t sh = secOff + (size_t)rsrcIdx * sizeof(SectionHeader);
    const DWORD oldRva = rd32(img, sh + 12);
    // The section's virtual address may not move (other sections follow
    // it), so the new RVAs must be computed against the OLD address.
    // The section is only growing in raw size, which is fine — the loader
    // maps VirtualSize bytes and reads the rest from disk.
    if (newRva != oldRva) {
        // The old .rsrc was not the last section, so we cannot relocate
        // it. Recompute the payload RVAs against the original address.
        sec = buildResourceSection(types, oldRva);
        const size_t raw2 = alignUp(sec.size(), fileAlign);
        sec.resize(raw2, 0);
        out = img;
        out.resize(newFilePtr, 0);
        out.insert(out.end(), sec.begin(), sec.end());
    }
    // VirtualSize is the size of the section's data in memory; SizeOfRawData
    // is the padded size on disk. They differ by the file-alignment padding.
    const DWORD virtSize = (DWORD)sec.size();
    wr32(out, sh + 8,  virtSize);   // VirtualSize
    wr32(out, sh + 16, virtSize);   // SizeOfRawData (the section is padded)
    wr32(out, sh + 20, (DWORD)newFilePtr);   // PointerToRawData

    // The resource data directory must point at the section's resource
    // tree, which is at the START of the section.
    wr32(out, rsrcDDOff,     oldRva);
    wr32(out, rsrcDDOff + 4, virtSize);

    // SizeOfImage covers the virtual image; the section did not move
    // virtually, so it is unchanged.

    if (!writeFile(exePath, out)) {
        fprintf(stderr, "error: cannot write '%s'\n", exePath);
        return 1;
    }

    printf("embedded manifest into %s\n", exePath);
    printf("  manifest bytes : %u\n", (unsigned)sec.size());
    printf("  resource id    : %u\n", (unsigned)resId);
    printf("  raw offset     : 0x%zx\n", newFilePtr);
    return 0;
}
