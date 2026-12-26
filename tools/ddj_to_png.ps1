param([string[]]$Paths, [string]$OutDir = "$env:TEMP\ddj_png", [string]$ListFile = "")
if ($ListFile) { $Paths = Get-Content $ListFile }

Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

foreach ($p in $Paths) {
  if (-not (Test-Path $p)) { Write-Host "missing: $p"; continue }
  $b = [IO.File]::ReadAllBytes($p)
  if ([Text.Encoding]::ASCII.GetString($b, 0, 7) -ne "JMXVDDJ") { Write-Host "not ddj: $p"; continue }
  $ddsOff = 20
  $h = [int][BitConverter]::ToUInt32($b, $ddsOff + 12)
  $w = [int][BitConverter]::ToUInt32($b, $ddsOff + 16)
  $fcc = [Text.Encoding]::ASCII.GetString($b, $ddsOff + 84, 4).Trim([char]0)
  $bpp = [BitConverter]::ToUInt32($b, $ddsOff + 88)
  if ($fcc -ne "" -or ($bpp -ne 32 -and $bpp -ne 16)) { Write-Host ("skip {0} ({1}x{2} fourcc='{3}' bpp={4})" -f (Split-Path $p -Leaf), $w, $h, $fcc, $bpp); continue }

  $dataOff = $ddsOff + 128
  $bmp = New-Object System.Drawing.Bitmap($w, $h, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $rect = New-Object System.Drawing.Rectangle(0, 0, $w, $h)
  $bd = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::WriteOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $stride = $bd.Stride
  $buf = New-Object byte[] ($stride * $h)
  $rm = [BitConverter]::ToUInt32($b, $ddsOff + 92); $gm = [BitConverter]::ToUInt32($b, $ddsOff + 96)
  $bm = [BitConverter]::ToUInt32($b, $ddsOff + 100); $am = [BitConverter]::ToUInt32($b, $ddsOff + 104)

  if ($bpp -eq 32) {
    for ($y = 0; $y -lt $h; $y++) {
      $src = $dataOff + $y * $w * 4; $dst = $y * $stride
      for ($x = 0; $x -lt $w; $x++) {
        $o = $src + $x * 4
        $buf[$dst]     = $b[$o]      # B
        $buf[$dst + 1] = $b[$o + 1]  # G
        $buf[$dst + 2] = $b[$o + 2]  # R
        $buf[$dst + 3] = $b[$o + 3]  # A
        $dst += 4
      }
    }
  } else {
    $rBits = 0; $t = $rm; while (($t -band 1) -eq 1) { $rBits++; $t = $t -shr 1 }
    $gBits = 0; $t = $gm; while (($t -band 1) -eq 1) { $gBits++; $t = $t -shr 1 }
    $bBits = 0; $t = $bm; while (($t -band 1) -eq 1) { $bBits++; $t = $t -shr 1 }
    $aBits = 0; if ($am -ne 0) { $t = $am; while (($t -band 1) -eq 1) { $aBits++; $t = $t -shr 1 } }
    $rShift = $rShift
    $gShift = 0; $t2 = $gm; while ($t2 -gt 1) { $gShift++; $t2 = $t2 -shr 1 }
    $aShift = 15 - $aBits
    for ($y = 0; $y -lt $h; $y++) {
      $src = $dataOff + $y * $w * 2; $dst = $y * $stride
      for ($x = 0; $x -lt $w; $x++) {
        $px = [BitConverter]::ToUInt16($b, $src + $x * 2)
        $rr = ($px -band $rm) -shr $rShift
        $gg = ($px -band $gm) -shr $gShift
        $bb = $px -band $bm
        $rr8 = [math]::Min(255, (($rr -shl (8 - $rBits)) + ($rr -shr ($rBits - 3))))
        $gg8 = [math]::Min(255, (($gg -shl (8 - $gBits)) + ($gg -shr ($gBits - 3))))
        $bb8 = [math]::Min(255, (($bb -shl (8 - $bBits)) + ($bb -shr ($bBits - 3))))
        $aa8 = 255
        if ($aBits -gt 0) { $aa8 = if ((($px -band $am) -shr $aShift) -gt 0) { 255 } else { 0 } }
        $buf[$dst] = $bb8; $buf[$dst + 1] = $gg8; $buf[$dst + 2] = $rr8; $buf[$dst + 3] = $aa8
        $dst += 4
      }
    }
  }
  [System.Runtime.InteropServices.Marshal]::Copy($buf, 0, $bd.Scan0, $buf.Length)
  $bmp.UnlockBits($bd)
  $out = "{0}\{1}.png" -f $OutDir, [IO.Path]::GetFileNameWithoutExtension($p)
  $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
  Write-Host ("ok {0}: {1}x{2} bpp={3} -> {4}" -f (Split-Path $p -Leaf), $w, $h, $bpp, $out)
}

