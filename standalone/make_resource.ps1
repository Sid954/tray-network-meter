param(
    [string]$Out = "standalone\build\tnm.res.obj",
    [string]$Version = "1.3.2",
    [string]$Only = "",
    [string]$FileDescription = "Tray Network Meter",
    [string]$InternalName = "TrayNetworkMeter",
    [string]$OriginalFilename = "TrayNetworkMeter.exe",
    # Extra RT_RCDATA leaves for the portable launcher: "id=path" (id 101, 102, ...).
    [string[]]$Payload = @(),
    # Optional standalone .ico file (installer icon, docs/logo) built from the same images.
    [string]$IcoOut = "",
    # Optional PNG of the icon/logo ("path" or "path=size", default 256).
    [string]$PngOut = ""
)
# ---------------------------------------------------------------------------
# Tray Network Meter standalone resource object (COFF .rsrc$01/.rsrc$02)
# ---------------------------------------------------------------------------
# Windhawk's clang toolchain ships no windres/rc, so this script builds the resource
# section by hand: icon (drawn from the app's DrawBrandMark shapes), application
# manifest (PerMonitorV2, longPathAware, asInvoker, Win10/11), VERSIONINFO 1.3.2.
# Output is an x86_64 COFF object with two sections in MinGW's resource layout
# (.rsrc$01 directory tree with ADDR32NB relocations into .rsrc$02 data), which
# lld links directly.
#
# Resource tree shape: root (types) -> type dir (names) -> name dir (languages) ->
# data entry. That is three directory levels; the language live in the name dir.
# ---------------------------------------------------------------------------
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

# ------------------------------ icon generation -----------------------------
function New-IconBitmap([int]$s) {
    $bmp = New-Object System.Drawing.Bitmap($s, $s, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)
    $d = [single]($s * 0.29 * 2)
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $path.AddArc(0, 0, $d, $d, 180, 90)
    $path.AddArc([single]($s - $d), 0, $d, $d, 270, 90)
    $path.AddArc([single]($s - $d), [single]($s - $d), $d, $d, 0, 90)
    $path.AddArc(0, [single]($s - $d), $d, $d, 90, 90)
    $path.CloseFigure()
    # Pitch Black palette: surface2 fill, hairlineBright edge, accentWarm pulse line.
    $brush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 0x16, 0x1A, 0x1D))
    $g.FillPath($brush, $path)
    $penW = [single][Math]::Max(1.0, $s / 28.0)
    $penB = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(255, 0x3A, 0x40, 0x46), $penW)
    $g.DrawPath($penB, $path)
    $u = $s / 28.0
    $px = [single[]]@((5.5*$u), (15.5*$u), (9.8*$u), (15.5*$u), (12.6*$u), (8.5*$u), (15.8*$u), (20.5*$u), (18.4*$u), (15.5*$u), (22.5*$u), (15.5*$u))
    $pts = @()
    for ($i = 0; $i -lt 6; $i++) { $pts += New-Object System.Drawing.PointF($px[$i*2], $px[$i*2+1]) }
    $pulse = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(255, 0xE5, 0xA8, 0x4B), [single][Math]::Max(1.6, 2.0 * $u))
    $pulse.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $pulse.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $pulse.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
    $g.DrawLines($pulse, [System.Drawing.PointF[]]$pts)
    $g.Dispose()
    return $bmp
}

function Get-IconEntryBytes([System.Drawing.Bitmap]$bmp, [bool]$png) {
    $w = $bmp.Width; $h = $bmp.Height
    if ($png) {
        $ms = New-Object System.IO.MemoryStream
        $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        return ,$ms.ToArray()
    }
    $rect = New-Object System.Drawing.Rectangle(0, 0, $w, $h)
    $data = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $stride = $data.Stride
    $raw = New-Object byte[] ($stride * $h)
    [System.Runtime.InteropServices.Marshal]::Copy($data.Scan0, $raw, 0, $raw.Length)
    $bmp.UnlockBits($data)
    $maskStride = [int]((([Math]::Floor(($w + 31) / 32)) * 4))
    $xorSize = $w * $h * 4
    $andSize = $maskStride * $h
    $ms = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter($ms)
    # BITMAPINFOHEADER (height doubled: XOR + AND mask)
    $bw.Write([uint32]40); $bw.Write([int32]$w); $bw.Write([int32]($h * 2))
    $bw.Write([uint16]1); $bw.Write([uint16]32); $bw.Write([uint32]0)
    $bw.Write([uint32]($xorSize + $andSize)); $bw.Write([int32]0); $bw.Write([int32]0)
    $bw.Write([uint32]0); $bw.Write([uint32]0)
    for ($y = $h - 1; $y -ge 0; $y--) { $bw.Write($raw, $y * $stride, $w * 4) }
    $zeros = New-Object byte[] $andSize
    $bw.Write($zeros)
    $bw.Flush()
    return ,$ms.ToArray()
}

$iconSizes = @(16, 24, 32, 48, 64, 256)
$iconImages = @()
foreach ($sz in $iconSizes) {
    $bmp = New-IconBitmap $sz
    $bytes = Get-IconEntryBytes $bmp ($sz -ge 256)
    $bmp.Dispose()
    $iconImages += @{ W = $sz; H = $sz; Bytes = $bytes }
}
$gms = New-Object System.IO.MemoryStream
$gbw = New-Object System.IO.BinaryWriter($gms)
$gbw.Write([uint16]0); $gbw.Write([uint16]1); $gbw.Write([uint16]$iconImages.Count)
for ($i = 0; $i -lt $iconImages.Count; $i++) {
    $img = $iconImages[$i]
    $wb = if ($img.W -ge 256) { 0 } else { $img.W }
    $gbw.Write([byte]$wb); $gbw.Write([byte]$wb); $gbw.Write([byte]0); $gbw.Write([byte]0)
    $gbw.Write([uint16]1); $gbw.Write([uint16]32)
    $gbw.Write([uint32]$img.Bytes.Length); $gbw.Write([uint16]($i + 1))
}
$gbw.Flush()
$groupIconBytes = $gms.ToArray()

if ($IcoOut) {
    $icoMs = New-Object System.IO.MemoryStream
    $icoBw = New-Object System.IO.BinaryWriter($icoMs)
    $icoBw.Write([uint16]0); $icoBw.Write([uint16]1); $icoBw.Write([uint16]$iconImages.Count)
    $icoOff = 6 + 16 * $iconImages.Count
    for ($i = 0; $i -lt $iconImages.Count; $i++) {
        $img = $iconImages[$i]
        $wb = if ($img.W -ge 256) { 0 } else { $img.W }
        $icoBw.Write([byte]$wb); $icoBw.Write([byte]$wb); $icoBw.Write([byte]0); $icoBw.Write([byte]0)
        $icoBw.Write([uint16]1); $icoBw.Write([uint16]32)
        $icoBw.Write([uint32]$img.Bytes.Length); $icoBw.Write([uint32]$icoOff)
        $icoOff += $img.Bytes.Length
    }
    foreach ($img in $iconImages) { $icoBw.Write($img.Bytes) }
    $icoBw.Flush()
    $icoDir = Split-Path -Parent $IcoOut
    if ($icoDir -and !(Test-Path -LiteralPath $icoDir)) { New-Item -ItemType Directory -Path $icoDir -Force | Out-Null }
    [System.IO.File]::WriteAllBytes($IcoOut, $icoMs.ToArray())
    Write-Output ("icon file: {0} ({1} bytes)" -f $IcoOut, $icoMs.Length)
}

if ($PngOut) {
    $pngPath = $PngOut
    $pngSize = 256
    $eqi = $PngOut.IndexOf('=')
    if ($eqi -gt 0) { $pngPath = $PngOut.Substring(0, $eqi); $pngSize = [int]$PngOut.Substring($eqi + 1) }
    $pngDir = Split-Path -Parent $pngPath
    if ($pngDir -and !(Test-Path -LiteralPath $pngDir)) { New-Item -ItemType Directory -Path $pngDir -Force | Out-Null }
    $pngBmp = New-IconBitmap $pngSize
    $pngBmp.Save($pngPath, [System.Drawing.Imaging.ImageFormat]::Png)
    $pngBmp.Dispose()
    Write-Output ("logo png: {0} ({1}x{1})" -f $pngPath, $pngSize)
}

# ------------------------------- manifest -----------------------------------
$manifest = @"
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <assemblyIdentity type="win32" name="TrayNetworkMeter" version="$Version.0" processorArchitecture="amd64"/>
  <description>Tray Network Meter</description>
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security>
      <requestedPrivileges>
        <requestedExecutionLevel level="asInvoker" uiAccess="false"/>
      </requestedPrivileges>
    </security>
  </trustInfo>
  <compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1">
    <application>
      <supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/>
    </application>
  </compatibility>
  <application xmlns="urn:schemas-microsoft-com:asm.v3">
    <windowsSettings>
      <dpiAwareness xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">PerMonitorV2</dpiAwareness>
      <longPathAware xmlns="http://schemas.microsoft.com/SMI/2016/WindowsSettings">true</longPathAware>
    </windowsSettings>
  </application>
</assembly>
"@
$manifestBytes = [System.Text.Encoding]::UTF8.GetBytes($manifest)

# ------------------------------ version info --------------------------------
function Concat-Bytes([byte[][]]$parts) {
    $ms = New-Object System.IO.MemoryStream
    foreach ($p in $parts) { if ($p -and $p.Length -gt 0) { $ms.Write($p, 0, $p.Length) } }
    return ,$ms.ToArray()
}
function Pad4([byte[]]$b) {
    $pad = (4 - ($b.Length % 4)) % 4
    if ($pad -eq 0) { return ,$b }
    $out = New-Object byte[] ($b.Length + $pad)
    [Array]::Copy($b, $out, $b.Length)
    return ,$out
}
function Utf16z([string]$s) {
    return ,([System.Text.Encoding]::Unicode.GetBytes($s + "`0"))
}
function New-VsBlock([string]$key, [int]$wType, [int]$valueLen, [byte[]]$value, [byte[]]$children) {
    # VS_VERSIONINFO block: wLength, wValueLength, wType, szKey, pad, value, pad, children.
    $ms = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter($ms)
    $bw.Write([uint16]0)
    $bw.Write([uint16]$valueLen)
    $bw.Write([uint16]$wType)
    $bw.Write([System.Text.Encoding]::Unicode.GetBytes($key + [char]0))
    while (($ms.Length % 4) -ne 0) { $bw.Write([byte]0) }
    if ($value -and $value.Length -gt 0) {
        $bw.Write($value)
        while (($ms.Length % 4) -ne 0) { $bw.Write([byte]0) }
    }
    if ($children -and $children.Length -gt 0) { $bw.Write($children) }
    $bw.Flush()
    $all = $ms.ToArray()
    [BitConverter]::GetBytes([uint16]$all.Length).CopyTo($all, 0)
    return ,$all
}
function New-StringBlock([string]$k, [string]$v) {
    $vb = Utf16z $v
    return ,(New-VsBlock $k 1 ($v.Length + 1) $vb $null)
}
$verParts = $Version.Split('.')
$vMajor = [int]$verParts[0]; $vMinor = [int]$verParts[1]; $vBuild = if ($verParts.Count -gt 2) { [int]$verParts[2] } else { 0 }
$fm = New-Object System.IO.MemoryStream
$fbw = New-Object System.IO.BinaryWriter($fm)
$fbw.Write([uint32]4277077181); $fbw.Write([uint32]0x00010000)   # 0xFEEF04BD, 1.0
$fbw.Write([uint32](($vMajor -shl 16) -bor $vMinor)); $fbw.Write([uint32](($vBuild -shl 16) -bor 0))
$fbw.Write([uint32](($vMajor -shl 16) -bor $vMinor)); $fbw.Write([uint32](($vBuild -shl 16) -bor 0))
$fbw.Write([uint32]0x3F); $fbw.Write([uint32]0)
$fbw.Write([uint32]0x40004); $fbw.Write([uint32]1); $fbw.Write([uint32]0)
$fbw.Write([uint32]0); $fbw.Write([uint32]0)   # dwFileDateMS, dwFileDateLS
$fbw.Flush()
if ($fm.Length -ne 52) { throw "VS_FIXEDFILEINFO must be 52 bytes, got $($fm.Length)" }
$fixed = $fm.ToArray()
$strings = Concat-Bytes @(
    (New-StringBlock 'CompanyName' 'Tray Network Meter'),
    (New-StringBlock 'FileDescription' $FileDescription),
    (New-StringBlock 'FileVersion' $Version),
    (New-StringBlock 'InternalName' $InternalName),
    (New-StringBlock 'OriginalFilename' $OriginalFilename),
    (New-StringBlock 'ProductName' 'Tray Network Meter'),
    (New-StringBlock 'ProductVersion' $Version)
)
$stringTable = New-VsBlock '040904B0' 1 0 $null $strings
$stringFileInfo = New-VsBlock 'StringFileInfo' 1 0 $null $stringTable
$translation = New-Object byte[] 4
[BitConverter]::GetBytes([uint16]0x0409).CopyTo($translation, 0)
[BitConverter]::GetBytes([uint16]0x04B0).CopyTo($translation, 2)
$var = New-VsBlock 'Translation' 0 4 $translation $null
$varFileInfo = New-VsBlock 'VarFileInfo' 1 0 $null $var
$versionBytes = New-VsBlock 'VS_VERSION_INFO' 0 52 $fixed (Concat-Bytes @($stringFileInfo, $varFileInfo))

# ---------------------------- resource tree ---------------------------------
# Leaves: type, name (id), language, bytes
$leaves = @()
for ($i = 0; $i -lt $iconImages.Count; $i++) {
    $leaves += [pscustomobject]@{ Type = 3; Name = ($i + 1); Lang = 1033; Bytes = $iconImages[$i].Bytes }
}
$leaves += [pscustomobject]@{ Type = 14; Name = 1; Lang = 1033; Bytes = $groupIconBytes }
$leaves += [pscustomobject]@{ Type = 16; Name = 1; Lang = 1033; Bytes = $versionBytes }
$leaves += [pscustomobject]@{ Type = 24; Name = 1; Lang = 1033; Bytes = $manifestBytes }
foreach ($p in $Payload) {
    $eq = $p.IndexOf('=')
    if ($eq -lt 1) { throw "Payload entry must be id=path: $p" }
    $id = [int]$p.Substring(0, $eq)
    $path = $p.Substring($eq + 1)
    if (!(Test-Path -LiteralPath $path)) { throw "Payload file not found: $path" }
    $leaves += [pscustomobject]@{ Type = 10; Name = $id; Lang = 1033; Bytes = [System.IO.File]::ReadAllBytes($path) }
}
if ($Only) {
    $keep = @($Only.Split(",") | ForEach-Object { [int]$_ })
    $leaves = @($leaves | Where-Object { $keep -contains [int]$_.Type })
}
$types = @($leaves | Group-Object Type | Sort-Object { [int]$_.Name })

# Three directory levels: root (type) -> type dir (name) -> name dir (language -> data entry).
$cursor = 0
function Alloc([int]$n) { $script:off = $script:cursor; $script:cursor += $n; return $script:off }
$rootOff = Alloc (16 + $types.Count * 8)
$typeDirOff = @{}
foreach ($t in $types) {
    $names = @($t.Group | Group-Object Name | Sort-Object { [int]$_.Name })
    $typeDirOff[[int]$t.Name] = Alloc (16 + $names.Count * 8)
}
$nameDirOff = @{}
foreach ($t in $types) {
    $names = @($t.Group | Group-Object Name | Sort-Object { [int]$_.Name })
    foreach ($ng in $names) {
        $langs = @($ng.Group | Group-Object Lang | Sort-Object { [int]$_.Name })
        $nameDirOff["$($t.Name):$($ng.Name)"] = Alloc (16 + $langs.Count * 8)
    }
}
$dataEntryOff = @{}
foreach ($leaf in $leaves) {
    $dataEntryOff["$($leaf.Type):$($leaf.Name):$($leaf.Lang)"] = Alloc 16
}
$treeSize = $cursor
$dataOff = @()
$dataCursor = 0
foreach ($leaf in $leaves) {
    while (($dataCursor % 4) -ne 0) { $dataCursor++ }
    $dataOff += $dataCursor
    $dataCursor += $leaf.Bytes.Length
}
while (($dataCursor % 4) -ne 0) { $dataCursor++ }
$dataSize = $dataCursor
$sec = New-Object byte[] $treeSize
$dataSec = New-Object byte[] $dataSize
$relocs = @()

function OrHigh([int]$v) { return [uint32]([int64]$v + 2147483648) }
function Put16([int]$off, [int]$v) { [BitConverter]::GetBytes([uint16]$v).CopyTo($sec, $off) }
function Put32([int]$off, [uint32]$v) { [BitConverter]::GetBytes([uint32]$v).CopyTo($sec, $off) }
function PutDirHeader([int]$off, [int]$named, [int]$ids) {
    Put16 ($off + 12) $named
    Put16 ($off + 14) $ids
}
# Root: type -> type dir
PutDirHeader $rootOff 0 $types.Count
$e = $rootOff + 16
foreach ($t in $types) {
    Put32 $e ([uint32]([int]$t.Name)); Put32 ($e + 4) (OrHigh $typeDirOff[[int]$t.Name]); $e += 8
}
# Type dirs: name -> name dir
foreach ($t in $types) {
    $names = @($t.Group | Group-Object Name | Sort-Object { [int]$_.Name })
    $off = $typeDirOff[[int]$t.Name]
    PutDirHeader $off 0 $names.Count
    $e = $off + 16
    foreach ($ng in $names) {
        Put32 $e ([uint32]([int]$ng.Name)); Put32 ($e + 4) (OrHigh $nameDirOff["$($t.Name):$($ng.Name)"]); $e += 8
    }
}
# Name dirs: language -> data entry (leaf)
foreach ($t in $types) {
    $names = @($t.Group | Group-Object Name | Sort-Object { [int]$_.Name })
    foreach ($ng in $names) {
        $langs = @($ng.Group | Group-Object Lang | Sort-Object { [int]$_.Name })
        $off = $nameDirOff["$($t.Name):$($ng.Name)"]
        PutDirHeader $off 0 $langs.Count
        $e = $off + 16
        foreach ($lg in $langs) {
            Put32 $e ([uint32]([int]$lg.Name))
            Put32 ($e + 4) ([uint32]($dataEntryOff["$($t.Name):$($ng.Name):$($lg.Name)"]))
            $e += 8
        }
    }
}
# Data entries: OffsetToData is an addend (offset in .rsrc$02) fixed up by ADDR32NB relocation
for ($i = 0; $i -lt $leaves.Count; $i++) {
    $leaf = $leaves[$i]
    $de = $dataEntryOff["$($leaf.Type):$($leaf.Name):$($leaf.Lang)"]
    Put32 $de ([uint32]$dataOff[$i])
    $relocs += $de
    Put32 ($de + 4) ([uint32]$leaf.Bytes.Length)
    Put32 ($de + 8) 0
    Put32 ($de + 12) 0
    [Array]::Copy($leaf.Bytes, 0, $dataSec, $dataOff[$i], $leaf.Bytes.Length)
}

# ------------------------------- COFF object --------------------------------
$outDir = Split-Path -Parent $Out
if ($outDir -and !(Test-Path $outDir)) { New-Item -ItemType Directory -Force $outDir | Out-Null }
$coff = New-Object System.IO.MemoryStream
$cbw = New-Object System.IO.BinaryWriter($coff)
$cbw.Write([uint16]0x8664)      # Machine AMD64
$cbw.Write([uint16]2)           # NumberOfSections
$cbw.Write([uint32]0)           # TimeDateStamp
$cbw.Write([uint32]0)           # PointerToSymbolTable (patched)
$cbw.Write([uint32]0)           # NumberOfSymbols (patched: 4)
$cbw.Write([uint16]0)           # SizeOfOptionalHeader
$cbw.Write([uint16]0)           # Characteristics
$treeRawPtr = 100
$dataRawPtr = $treeRawPtr + $treeSize
$cbw.Write([System.Text.Encoding]::ASCII.GetBytes(".rsrc`$01"))
$cbw.Write([uint32]0); $cbw.Write([uint32]0)
$cbw.Write([uint32]$treeSize)
$cbw.Write([uint32]$treeRawPtr)
$cbw.Write([uint32]0)           # PointerToRelocations (patched)
$cbw.Write([uint32]0)           # PointerToLinenumbers
$cbw.Write([uint16]$relocs.Count); $cbw.Write([uint16]0)
$cbw.Write([uint32]0x40000040)
$cbw.Write([System.Text.Encoding]::ASCII.GetBytes(".rsrc`$02"))
$cbw.Write([uint32]0); $cbw.Write([uint32]0)
$cbw.Write([uint32]$dataSize)
$cbw.Write([uint32]$dataRawPtr)
$cbw.Write([uint32]0); $cbw.Write([uint32]0)
$cbw.Write([uint16]0); $cbw.Write([uint16]0)
$cbw.Write([uint32]0x40000040)
$cbw.Flush()
$cbw.Write($sec)
$cbw.Write($dataSec)
$relocStart = $coff.Position
foreach ($r in $relocs) {
    $cbw.Write([uint32]$r)
    $cbw.Write([uint32]2)       # symbol 2 = .rsrc$02
    $cbw.Write([uint16]3)       # IMAGE_REL_AMD64_ADDR32NB
}
$cbw.Flush()
$symStart = $coff.Position
function Write-SectionSymbol([string]$name, [int16]$secNum, [int]$size, [int]$nrel) {
    $cbw.Write([System.Text.Encoding]::ASCII.GetBytes($name))
    $cbw.Write([uint32]0)             # Value
    $cbw.Write([int16]$secNum)
    $cbw.Write([uint16]0)             # Type
    $cbw.Write([byte]3)               # StorageClass STATIC
    $cbw.Write([byte]1)               # NumberOfAuxSymbols
    # Aux section definition (18 bytes)
    $cbw.Write([uint32]$size)         # Length
    $cbw.Write([uint16]$nrel)
    $cbw.Write([uint16]0)
    $cbw.Write([uint32]0)             # COMDAT checksum
    $cbw.Write([uint16]0)             # Number
    $cbw.Write([byte]0)               # Selection
    $cbw.Write([byte]0); $cbw.Write([byte]0); $cbw.Write([byte]0)
}
Write-SectionSymbol ".rsrc`$01" 1 $treeSize $relocs.Count
Write-SectionSymbol ".rsrc`$02" 2 $dataSize 0
$cbw.Write([uint32]4)             # string table: size 4
$cbw.Flush()
$arr = $coff.ToArray()
[BitConverter]::GetBytes([uint32]$symStart).CopyTo($arr, 8)
[BitConverter]::GetBytes([uint32]4).CopyTo($arr, 12)
[BitConverter]::GetBytes([uint32]$relocStart).CopyTo($arr, 20 + 24)
[System.IO.File]::WriteAllBytes($Out, $arr)
Write-Output ("resource object: {0} bytes ({1} leaves, {2} relocs, tree {3} B, data {4} B)" -f $arr.Length, $leaves.Count, $relocs.Count, $treeSize, $dataSize)
