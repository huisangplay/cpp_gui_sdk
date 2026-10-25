# make_assets.ps1 — generate the sample media assets.
#
# Creates:
#   samples/assets/checker.png   — a 64x64 checkerboard (the Image widget demo)
#   samples/assets/spinner.avi   — a 12-frame BI_RGB animation (the Animate demo)
#
# The AVI is UNCOMPRESSED (BI_RGB), which is the only thing the Win32
# ANIMATE_CLASS control can play. A compressed AVI (H.264, MJPEG, DivX) is
# refused SILENTLY by that control, so the asset has to be raw.
#
# Usage:  powershell -ExecutionPolicy Bypass -File tools/make_assets.ps1

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$assets = Join-Path $root 'samples\assets'
New-Item -ItemType Directory -Force -Path $assets | Out-Null

# ============================================================================
#  checker.png
# ============================================================================
Add-Type -AssemblyName System.Drawing
$size = 64
$bmp = New-Object System.Drawing.Bitmap $size, $size
for ($y = 0; $y -lt $size; $y++) {
    for ($x = 0; $x -lt $size; $x++) {
        $cell = ([int]($x / 8) + [int]($y / 8)) % 2
        if ($cell -eq 0) { $c = [System.Drawing.Color]::FromArgb(64, 128, 180) }
        else            { $c = [System.Drawing.Color]::FromArgb(236, 240, 246) }
        $bmp.SetPixel($x, $y, $c)
    }
}
$bmp.Save((Join-Path $assets 'checker.png'), [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
Write-Host 'wrote checker.png'

# ============================================================================
#  spinner.avi
# ============================================================================
$W = 32
$H = 32
$frames = 12
$fps = 12

function New-FrameBytes([int]$frameIndex, [int]$w, [int]$h) {
    $stride = $w * 3
    $pad = (4 - ($stride % 4)) % 4
    $rowBytes = $stride + $pad
    $buf = New-Object byte[] ($rowBytes * $h)
    $cx = ($w - 1) / 2.0
    $cy = ($h - 1) / 2.0
    $angle = 2.0 * [Math]::PI * $frameIndex / $frames

    for ($y = 0; $y -lt $h; $y++) {
        # BI_RGB rows are stored BOTTOM-UP.
        $rowStart = ($h - 1 - $y) * $rowBytes
        for ($x = 0; $x -lt $w; $x++) {
            $dx = $x - $cx
            $dy = $y - $cy
            $dist = [Math]::Sqrt($dx * $dx + $dy * $dy)
            $a = [Math]::Atan2($dy, $dx) - $angle
            while ($a -lt 0) { $a += 2.0 * [Math]::PI }
            while ($a -ge 2.0 * [Math]::PI) { $a -= 2.0 * [Math]::PI }
            $wedge = (($a -lt ([Math]::PI / 4)) -or ($a -gt (1.75 * [Math]::PI)))

            if (($dist -le 13.5) -and $wedge) { $r = 250; $g = 200; $b = 60 }
            elseif ($dist -le 14.5)             { $r = 40;  $g = 60;  $b = 90 }
            else                               { $r = 16;  $g = 20;  $b = 28 }

            $o = $rowStart + $x * 3
            $buf[$o]     = $b   # blue
            $buf[$o + 1] = $g   # green
            $buf[$o + 2] = $r   # red
        }
    }
    return , $buf
}

# One writer over one stream: the whole file is assembled in place and the
# few size fields are patched afterwards.
#
# NOTE: the writer variable is `$bw`, not `$w` — PowerShell variable names
# are case-INSENSITIVE, so `$w` would collide with `$W` (the frame width)
# and the writer would end up being overwritten by the number 32.
$ms = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter $ms

function Put-Ascii([string]$s) { $bw.Write([System.Text.Encoding]::ASCII.GetBytes($s)) }
function Put-U8([byte]$v)      { $bw.Write([byte]$v) }
function Put-U16([uint16]$v)   { $bw.Write([uint16]$v) }
function Put-U32([uint32]$v)   { $bw.Write([uint32]$v) }
function Put-I32([int32]$v)    { $bw.Write([int32]$v) }
function Put-Bytes($bytes)      { $bw.Write($bytes) }

# The frame data is built FIRST, because avih needs the frame size to fill
# in dwSuggestedBufferSize / dwMaxBytesPerSec.
$frameData = New-Object System.Collections.ArrayList
for ($i = 0; $i -lt $frames; $i++) {
    [void]$frameData.Add((New-FrameBytes $i $W $H))
}
$frameSize = $frameData[0].Length

# ---- RIFF header ------------------------------------------------------------
Put-Ascii 'RIFF'
$riffSizePos = $ms.Position
Put-U32 0                 # patched at the end
Put-Ascii 'AVI '
$bodyStart = $ms.Position

# ---- hdrl -------------------------------------------------------------------
Put-Ascii 'LIST'
$hdrlListSizePos = $ms.Position
Put-U32 0                 # patched at the end
$hdrlStart = $ms.Position
Put-Ascii 'hdrl'

# avih (MainAVIHeader, 56 bytes)
Put-Ascii 'avih'
Put-U32 56
Put-U32 ([uint32][int](1000000 / $fps))   # dwMicroSecPerFrame
Put-U32 ([uint32]($frameSize * $fps))     # dwMaxBytesPerSec
Put-U32 0                                  # dwPaddingGranularity
Put-U32 0x10                               # dwFlags = AVIF_HASINDEX
Put-U32 ([uint32]$frames)                  # dwTotalFrames
Put-U32 0                                  # dwInitialFrames
Put-U32 1                                  # dwStreams
Put-U32 ([uint32]$frameSize)               # dwSuggestedBufferSize
Put-U32 ([uint32]$W)                       # dwWidth
Put-U32 ([uint32]$H)                       # dwHeight
Put-U32 0; Put-U32 0; Put-U32 0; Put-U32 0 # dwReserved[4]

# LIST strl
Put-Ascii 'LIST'
$strlListSizePos = $ms.Position
Put-U32 0                 # patched at the end
$strlStart = $ms.Position
Put-Ascii 'strl'

# strh (AVIStreamHeader, 56 bytes)
Put-Ascii 'strh'
Put-U32 56
Put-Ascii 'vids'          # fccType
Put-Ascii 'DIB '          # fccHandler
Put-U32 0                 # dwFlags
Put-U16 0                 # wPriority
Put-U16 0                 # wLanguage
Put-U32 0                 # dwInitialFrames
Put-U32 1                 # dwScale
Put-U32 ([uint32]$fps)    # dwRate
Put-U32 0                 # dwStart
Put-U32 ([uint32]$frames) # dwLength
Put-U32 ([uint32]$frameSize)  # dwSuggestedBufferSize
Put-U32 0                 # dwQuality
Put-U32 0                 # dwSampleSize
Put-U16 0; Put-U16 0; Put-U16 ([uint16]$W); Put-U16 ([uint16]$H)  # rcFrame

# strf (BITMAPINFOHEADER, 40 bytes)
Put-Ascii 'strf'
Put-U32 40
Put-U32 40                # biSize
Put-I32 $W                # biWidth
Put-I32 $H                # biHeight
Put-U16 1                 # biPlanes
Put-U16 24                # biBitCount
Put-U32 0                 # biCompression = BI_RGB
Put-U32 ([uint32]$frameSize)  # biSizeImage
Put-I32 0; Put-I32 0      # biXPelsPerMeter / biYPelsPerMeter
Put-U32 0; Put-U32 0      # biClrUsed / biClrImportant

$strlEnd = $ms.Position
$ms.Position = $strlListSizePos; Put-U32 ([uint32]($strlEnd - $strlStart)); $ms.Position = $strlEnd

$hdrlEnd = $ms.Position
$ms.Position = $hdrlListSizePos; Put-U32 ([uint32]($hdrlEnd - $hdrlStart)); $ms.Position = $hdrlEnd

# ---- movi -------------------------------------------------------------------
Put-Ascii 'LIST'
$moviListSizePos = $ms.Position
Put-U32 0                 # patched at the end
$moviStart = $ms.Position
Put-Ascii 'movi'

$index = New-Object System.Collections.ArrayList
for ($i = 0; $i -lt $frames; $i++) {
    $chunkStart = $ms.Position
    Put-Ascii '00db'
    Put-U32 ([uint32]$frameSize)
    [void]$index.Add(@{ Offset = $chunkStart - $moviStart; Size = $frameSize })
    Put-Bytes $frameData[$i]
    if (($frameSize % 2) -ne 0) { Put-U8 0 }   # AVI chunks are word-aligned
}

$moviEnd = $ms.Position
$ms.Position = $moviListSizePos; Put-U32 ([uint32]($moviEnd - $moviStart)); $ms.Position = $moviEnd

# ---- idx1 -------------------------------------------------------------------
Put-Ascii 'idx1'
Put-U32 ([uint32](16 * $frames))
foreach ($e in $index) {
    Put-Ascii '00db'
    Put-U32 0x10           # AVIIF_KEYFRAME
    Put-U32 ([uint32]$e.Offset)
    Put-U32 ([uint32]$e.Size)
}

# ---- patch the top-level RIFF size -----------------------------------------
$fileEnd = $ms.Position
$ms.Position = $riffSizePos; Put-U32 ([uint32]($fileEnd - 8)); $ms.Position = $fileEnd

$outPath = Join-Path $assets 'spinner.avi'
$ms.Position = 0
$fs = [System.IO.File]::Create($outPath)
$ms.CopyTo($fs)
$fs.Close()
Write-Host "wrote spinner.avi ($((Get-Item $outPath).Length) bytes)"
