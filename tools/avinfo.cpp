// Parses an AVI file's main header (avih) and first stream header (strh/strf)
// so the codec and frame geometry are known before handing it to the
// Windows Animate control. The Animate control only plays uncompressed
// (BI_RGB / BI_RLE8) and some compressed streams, so the codec matters.
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <vector>
#include <algorithm>

#pragma pack(push,1)
struct Chunk {
    char     id[4];
    uint32_t size;
};
struct MainHeader {
    uint32_t dwMicroSecPerFrame;
    uint32_t dwMaxBytesPerSec;
    uint32_t dwPaddingGranularity;
    uint32_t dwFlags;
    uint32_t dwTotalFrames;
    uint32_t dwInitialFrames;
    uint32_t dwStreams;
    uint32_t dwSuggestedBufferSize;
    uint32_t dwWidth;
    uint32_t dwHeight;
    uint32_t dwReserved[4];
};
struct StreamHeader {
    char     fccType[4];
    char     fccHandler[4];
    uint32_t dwFlags;
    uint16_t wPriority;
    uint16_t wLanguage;
    uint32_t dwInitialFrames;
    uint32_t dwScale;
    uint32_t dwRate;
    uint32_t dwStart;
    uint32_t dwLength;
    uint32_t dwSuggestedBufferSize;
    uint32_t dwQuality;
    uint32_t dwSampleSize;
    int16_t  rcFrame[8];
};
struct BitmapInfoHeader {
    uint32_t biSize;
    int32_t  biWidth;
    int32_t  biHeight;
    uint16_t biPlanes;
    uint16_t biBitCount;
    uint32_t biCompression;
    uint32_t biSizeImage;
    int32_t  biXPelsPerMeter;
    int32_t  biYPelsPerMeter;
    uint32_t biClrUsed;
    uint32_t biClrImportant;
};
#pragma pack(pop)

static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint32_t le32(const uint8_t* p) { return rd32(p); }

int main(int argc, char** argv) {
    if (argc < 2) { printf("usage: avinfo <file.avi>\n"); return 2; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { printf("cannot open %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> data((size_t)size);
    if (fread(data.data(), 1, (size_t)size, f) != (size_t)size) { printf("short read\n"); fclose(f); return 1; }
    fclose(f);

    const uint8_t* d = data.data();
    if (memcmp(d, "RIFF", 4) != 0) { printf("not RIFF\n"); return 1; }
    uint32_t riffSize = le32(d + 4);
    if (memcmp(d + 8, "AVI ", 4) != 0) { printf("not AVI\n"); return 1; }
    printf("file size        : %ld bytes\n", size);
    printf("RIFF size        : %u (+8 = %u)\n", riffSize, riffSize + 8);

    // The RIFF container ends 8 bytes (the 'RIFF' id and the size field)
    // past the end of the data it declares.
    size_t riffEnd = std::min<size_t>((size_t)riffSize + 8, data.size());

    // Walk the top-level LIST chunks.
    size_t pos = 12;
    while (pos + 8 <= riffEnd) {
        const uint8_t* c = d + pos;
        char id[5] = {0};
        memcpy(id, c, 4);
        uint32_t csz = le32(c + 4);
        printf("\nchunk @%zu: '%s' size=%u\n", pos, id, csz);
        if (memcmp(id, "LIST", 4) == 0) {
            char listType[5] = {0};
            memcpy(listType, c + 8, 4);
            printf("  list type      : '%s'\n", listType);
            if (memcmp(listType, "hdrl", 4) == 0) {
                size_t p = pos + 12;
                size_t end = pos + 8 + csz;
                while (p + 8 <= end && p + 8 <= data.size()) {
                    const uint8_t* sc = d + p;
                    char sid[5] = {0};
                    memcpy(sid, sc, 4);
                    uint32_t ssz = le32(sc + 4);

                    // The stream header/format live in a nested LIST
                    // ("strl") inside hdrl, so recurse one level to
                    // reach strh/strf.
                    if (memcmp(sid, "LIST", 4) == 0) {
                        char sub[5] = {0};
                        memcpy(sub, sc + 8, 4);
                        printf("  list '%s' size=%u\n", sub, ssz);
                        size_t q = p + 12;
                        size_t qend = p + 8 + ssz;
                        while (q + 8 <= qend && q + 8 <= data.size()) {
                            const uint8_t* qc = d + q;
                            char qid[5] = {0};
                            memcpy(qid, qc, 4);
                            uint32_t qsz = le32(qc + 4);
                            printf("    sub chunk '%s' size=%u\n", qid, qsz);
                            if (memcmp(qid, "strh", 4) == 0 && qsz >= 56) {
                                StreamHeader sh{};
                                memcpy(&sh, qc + 8, 56);
                                char ftype[5] = {0}, fhand[5] = {0};
                                memcpy(ftype, sh.fccType, 4);
                                memcpy(fhand, sh.fccHandler, 4);
                                printf("      stream type  : '%s'\n", ftype);
                                printf("      handler/fcc  : '%s'\n", fhand);
                                printf("      scale/rate   : %u/%u -> %.2f fps\n", sh.dwScale, sh.dwRate,
                                       sh.dwScale ? (double)sh.dwRate / (double)sh.dwScale : 0.0);
                                printf("      length frames: %u\n", sh.dwLength);
                                printf("      sample size  : %u\n", sh.dwSampleSize);
                            } else if (memcmp(qid, "strf", 4) == 0 && qsz >= 40) {
                                BitmapInfoHeader bi{};
                                memcpy(&bi, qc + 8, 40);
                                const char* comp = "BI_RGB (uncompressed)";
                                switch (bi.biCompression) {
                                    case 0:  comp = "BI_RGB (uncompressed)"; break;
                                    case 1:  comp = "BI_RLE8"; break;
                                    case 2:  comp = "BI_RLE4"; break;
                                    case 10: comp = "BI_RGB (bitfields)"; break;
                                    case 0x30315643: comp = "cvid/Cinepak"; break;
                                    case 0x56585644: comp = "DX50/DivX"; break;
                                    case 0x4d4b4341: comp = "MJPG"; break;
                                    case 0x47494638: comp = "GIF"; break;
                                    default:  comp = "unknown"; break;
                                }
                                printf("      bitmap       : %u x %u, %u bpp, compression=%u (%s)\n",
                                       bi.biWidth, bi.biHeight, bi.biBitCount, bi.biCompression, comp);
                            }
                            q += 8 + qsz + (qsz & 1);
                        }
                    }
                    p += 8 + ssz + (ssz & 1);
                }
            }
        }
        pos += 8 + csz + (csz & 1);
        // Stop at the end of the RIFF container. The RIFF size field covers
        // everything after the first 8 bytes, so the walk must not run past
        // it — otherwise it reads whatever follows the file (a trailing
        // pad chunk, or unrelated bytes) and reports a bogus chunk.
        if (pos >= riffEnd) break;
    }
    printf("\n");
    return 0;
}
