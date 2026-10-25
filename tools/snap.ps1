param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Out,
    [int]$CropX = 0, [int]$CropY = 0, [int]$CropW = 0, [int]$CropH = 0,
    [int]$Scale = 100
)

# Launch a sample, bring it to the foreground, capture it, then close it.
#
# The capture script has to be Per-Monitor-V2 aware itself: an unaware
# process sees a DPI-aware application's window through the virtualizer, so
# GetWindowRect returns LOGICAL coordinates and CopyFromScreen grabs the
# top-left corner of the window instead of the whole thing.
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Snap {
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr v);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
}
"@

# DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = -4
[void][Snap]::SetProcessDpiAwarenessContext([IntPtr](-4))

$proc = Start-Process -FilePath ".\$Exe" -WorkingDirectory "." -PassThru
Start-Sleep -Seconds 3
$p = Get-Process -Id $proc.Id -ErrorAction Stop
[void][Snap]::SetForegroundWindow($p.MainWindowHandle)
Start-Sleep -Milliseconds 800

$r = New-Object Snap+RECT
[void][Snap]::GetWindowRect($p.MainWindowHandle, [ref]$r)
$w = $r.R - $r.L
$h = $r.B - $r.T
"window: $($r.L),$($r.T) ${w}x${h}"

$bmp = New-Object System.Drawing.Bitmap $w, $h
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)

if ($CropW -gt 0) {
    $rect = New-Object System.Drawing.Rectangle $CropX, $CropY, $CropW, $CropH
    $crop = $bmp.Clone($rect, $bmp.PixelFormat)
    $bmp.Dispose()
    $bmp = $crop
}
if ($Scale -ne 100) {
    $bw = [int]($bmp.Width * $Scale / 100); $bh = [int]($bmp.Height * $Scale / 100)
    $small = New-Object System.Drawing.Bitmap $bw, $bh
    $sg = [System.Drawing.Graphics]::FromImage($small)
    $sg.InterpolationMode = 'HighQualityBicubic'
    $sg.DrawImage($bmp, 0, 0, $bw, $bh)
    $sg.Dispose(); $bmp.Dispose(); $bmp = $small
}

$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose()
$bmp.Dispose()
"saved $Out"

if ($env:KEEP_RUNNING -ne "1") { Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue }
