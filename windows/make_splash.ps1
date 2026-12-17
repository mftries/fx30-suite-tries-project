param(
    [Parameter(Mandatory=$true)][string]$Src,
    [Parameter(Mandatory=$true)][string]$Dst
)
Add-Type -AssemblyName System.Drawing
$img = [System.Drawing.Image]::FromFile($Src)
$bmp = New-Object System.Drawing.Bitmap(640, 480, [System.Drawing.Imaging.PixelFormat]::Format24bppRgb)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.Clear([System.Drawing.Color]::Black)
$g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
$scale = [Math]::Min(640.0 / $img.Width, 480.0 / $img.Height)
$nw = [int][Math]::Round($img.Width * $scale)
$nh = [int][Math]::Round($img.Height * $scale)
$ox = [int]((640 - $nw) / 2)
$oy = [int]((480 - $nh) / 2)
$g.DrawImage($img, $ox, $oy, $nw, $nh)
$g.Dispose()
$img.Dispose()
$bmp.Save($Dst, [System.Drawing.Imaging.ImageFormat]::Bmp)
$bmp.Dispose()
Write-Output "OK: $Dst (640x480 24-bit BMP)"
