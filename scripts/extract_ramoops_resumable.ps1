# Resumable pstore extraction over "oem ramoops-hex" chunks.
#
# Downloads the pstore region chunk by chunk (default 32 KiB) and records
# progress in a JSON manifest next to the output file, so an interrupted
# run can be resumed by simply running the script again: chunks already
# marked "done" in the manifest are skipped and only missing/bad chunks
# are re-fetched. This deliberately uses the hex transport so it works
# with a plain fastboot binary and no extra USB drivers. For a one-pass
# binary dump (other slice) use:  fastboot fetch ramoops ramoops.bin
#
# Usage:
#   .\scripts\extract_ramoops_resumable.ps1                      # -> ramoops.bin (+ .manifest.json)
#   .\scripts\extract_ramoops_resumable.ps1 -ListOnly            # progress from manifest, no device needed
#   .\scripts\extract_ramoops_resumable.ps1 -ForceRestart        # discard manifest, start over
param(
    [string]$OutFile = "ramoops.bin",
    [string]$FastbootExe = "fastboot",
    [int]$ChunkSize = 32768,
    [switch]$ListOnly,
    [switch]$ForceRestart
)

$ErrorActionPreference = "Stop"

if ($ChunkSize -lt 4096 -or $ChunkSize -gt 131072) {
    throw ("ChunkSize must be between 4096 and 131072 (got {0})" -f $ChunkSize)
}

$manifestPath = "$OutFile.manifest.json"

function Format-HexAddr {
    param([AllowNull()][AllowEmptyString()][string]$Value)
    if ([string]::IsNullOrWhiteSpace($Value)) { return "" }
    $hex = $Value.Trim() -replace '^0[xX]', ''
    $v = [Convert]::ToInt64($hex, 16)
    return ("0x{0:x8}" -f $v)
}

function Save-Manifest {
    param($Manifest, [string]$Path)
    $json = ConvertTo-Json -InputObject $Manifest -Depth 6
    $tmp = "$Path.tmp"
    [System.IO.File]::WriteAllText($tmp, $json + "`n")
    Move-Item -LiteralPath $tmp -Destination $Path -Force
}

function Load-Manifest {
    param([string]$Path)
    try {
        $raw = [System.IO.File]::ReadAllText($Path)
        $m = $raw | ConvertFrom-Json
    } catch {
        throw ("Cannot read manifest '{0}' ({1}); fix it or re-run with -ForceRestart" -f $Path, $_.Exception.Message)
    }
    if ($null -eq $m -or $null -eq $m.total_size -or $null -eq $m.chunks) {
        throw ("Manifest '{0}' is missing total_size/chunks; re-run with -ForceRestart" -f $Path)
    }
    return $m
}

function Get-ChunkSha256 {
    param([byte[]]$Bytes)
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        $hash = $sha.ComputeHash($Bytes)
    } finally {
        $sha.Dispose()
    }
    return (($hash | ForEach-Object { $_.ToString("x2") }) -join "")
}

function Invoke-Fastboot {
    param([string[]]$FbArgs)
    # Capture via temp files: piping native stderr (2>&1) through the PS 5.1
    # pipeline mangles/hangs on real fastboot.exe output (ErrorRecords).
    $outTmp = [System.IO.Path]::GetTempFileName()
    $errTmp = [System.IO.Path]::GetTempFileName()
    try {
        $proc = Start-Process -FilePath $FastbootExe -ArgumentList $FbArgs -NoNewWindow -Wait -PassThru -RedirectStandardOutput $outTmp -RedirectStandardError $errTmp
        $lines = @()
        $lines += [System.IO.File]::ReadAllLines($outTmp)
        $lines += [System.IO.File]::ReadAllLines($errTmp)
        return [PSCustomObject]@{ Lines = $lines; ExitCode = $proc.ExitCode }
    } catch {
        throw ("Failed to run '{0} {1}': {2}" -f $FastbootExe, ($FbArgs -join " "), $_.Exception.Message)
    } finally {
        Remove-Item -LiteralPath $outTmp, $errTmp -Force -ErrorAction SilentlyContinue
    }
}

function Get-HexField {
    param([string]$Text, [string]$Name)
    if ($Text -match (([regex]::Escape($Name)) + '\s*=\s*(0x[0-9a-fA-F]+|[0-9a-fA-F]+)')) {
        return $Matches[1]
    }
    return ""
}

# ---------------- -ListOnly: manifest only, never touches fastboot ----------------
if ($ListOnly) {
    if (-not (Test-Path -LiteralPath $manifestPath)) {
        throw ("No manifest found at '{0}'; run first without -ListOnly" -f $manifestPath)
    }
    $manifest = Load-Manifest $manifestPath
    $total = [long]$manifest.total_size
    $chunks = @($manifest.chunks)
    $done = 0
    foreach ($c in $chunks) { if ($c.state -eq "done") { $done++ } }
    $missing = $chunks.Count - $done
    if ($chunks.Count -eq 0) { $pct = 100.0 } else { $pct = $done * 100.0 / $chunks.Count }
    $pctStr = $pct.ToString("0.0", [System.Globalization.CultureInfo]::InvariantCulture)
    Write-Output ("TOTAL {0} (0x{1:x6}) DONE {2} MISSING {3} ({4}%)" -f $total, $total, $done, $missing, $pctStr)
    $runStart = -1
    $runEnd = -1
    $runLen = 0
    for ($i = 0; $i -lt $chunks.Count; $i++) {
        if ($chunks[$i].state -eq "done") { continue }
        $off = [long]$chunks[$i].offset
        $len = [long]$chunks[$i].len
        if ($runStart -ge 0 -and $i -eq ($runEnd + 1)) {
            $runEnd = $i
            $runLen += $len
        } else {
            if ($runStart -ge 0) {
                $sOff = [long]$chunks[$runStart].offset
                $sEnd = $sOff + $runLen
                Write-Output ("MISSING 0x{0:x6}-0x{1:x6} len={2} chunk={3}..{4}" -f $sOff, $sEnd, $runLen, $runStart, $runEnd)
            }
            $runStart = $i
            $runEnd = $i
            $runLen = $len
        }
    }
    if ($runStart -ge 0) {
        $sOff = [long]$chunks[$runStart].offset
        $sEnd = $sOff + $runLen
        Write-Output ("MISSING 0x{0:x6}-0x{1:x6} len={2} chunk={3}..{4}" -f $sOff, $sEnd, $runLen, $runStart, $runEnd)
    }
    exit 0
}

# ---------------- 1. Ask the bootloader what pstore we have ----------------
$info = Invoke-Fastboot @("oem", "ramoops-info")
$infoText = ($info.Lines -join "`n")
if ($info.ExitCode -ne 0 -or $infoText -match 'FAILED') {
    throw ("Bootloader did not answer 'oem ramoops-info' (exit {0}): replug USB or reboot into fastboot and retry" -f $info.ExitCode)
}
if ($infoText -match 'no pstore') {
    throw "Bootloader reports 'no pstore': no ramoops region exposed (dmesg buffer not enabled?)"
}
$addrStr = Format-HexAddr (Get-HexField $infoText "addr")
$sizeStr = Format-HexAddr (Get-HexField $infoText "size")
$consoleStr = Format-HexAddr (Get-HexField $infoText "console")
$pmsgStr = Format-HexAddr (Get-HexField $infoText "pmsg")
if ([string]::IsNullOrEmpty($sizeStr)) {
    throw "Could not parse size from 'fastboot oem ramoops-info' output; is the device in fastboot with ramoops support?"
}
$sizeHex = $sizeStr -replace '^0x', ''
$totalSize = [Convert]::ToInt64($sizeHex, 16)
if ($totalSize -le 0) {
    throw ("Bootloader reported non-positive ramoops size '{0}'" -f $sizeStr)
}
# Generation identifies one pstore session: mixing chunks across a reboot
# (new DRAM contents at the same address layout) would corrupt the dump.
$generation = [PSCustomObject][ordered]@{
    addr    = $addrStr
    size    = $sizeStr
    console = $consoleStr
    pmsg    = $pmsgStr
}
$genStr = "addr={0};size={1};console={2};pmsg={3}" -f $addrStr, $sizeStr, $consoleStr, $pmsgStr

# ---------------- 2/3. Load or create the manifest ----------------
$manifest = $null
$fresh = $true
if ($ForceRestart -and (Test-Path -LiteralPath $manifestPath)) {
    Remove-Item -LiteralPath $manifestPath -Force
}
if (-not $ForceRestart -and (Test-Path -LiteralPath $manifestPath)) {
    $manifest = Load-Manifest $manifestPath
    $oldTotal = [long]$manifest.total_size
    $oldChunkSize = [int]$manifest.chunk_size
    $oldGen = $manifest.generation
    $oldGenStr = "addr={0};size={1};console={2};pmsg={3}" -f `
        (Format-HexAddr $oldGen.addr), (Format-HexAddr $oldGen.size), (Format-HexAddr $oldGen.console), (Format-HexAddr $oldGen.pmsg)
    if ($oldGenStr -ne $genStr -or $oldTotal -ne $totalSize) {
        throw ("Manifest '{0}' belongs to a different pstore session (was {1} total={2}, now {3} total={4}); refusing to mix sessions, use -ForceRestart to start over" -f `
            $manifestPath, $oldGenStr, $oldTotal, $genStr, $totalSize)
    }
    if ($oldChunkSize -ne $ChunkSize) {
        throw ("Manifest chunk_size={0} differs from -ChunkSize {1}; use -ForceRestart to start over" -f $oldChunkSize, $ChunkSize)
    }
    if (@($manifest.chunks).Count -eq 0 -and $totalSize -gt 0) {
        throw ("Manifest '{0}' has no chunks; re-run with -ForceRestart" -f $manifestPath)
    }
    $manifest.chunks = @($manifest.chunks)
    $fresh = $false
} else {
    $chunkList = New-Object System.Collections.ArrayList
    for ($off = 0; $off -lt $totalSize; $off += $ChunkSize) {
        $len = [Math]::Min([long]$ChunkSize, $totalSize - $off)
        [void]$chunkList.Add([PSCustomObject][ordered]@{
            offset   = [long]$off
            len      = [long]$len
            state    = "missing"
            sha256   = $null
            attempts = 0
        })
    }
    $manifest = [PSCustomObject][ordered]@{
        total_size       = [long]$totalSize
        chunk_size       = [int]$ChunkSize
        generation       = $generation
        chunks           = $chunkList.ToArray()
        complete_sha256  = $null
    }
}
$chunks = @($manifest.chunks)
$manifest.chunks = $chunks

# ---------------- 4. Create/reuse the output file, pre-sized ----------------
$fullOut = [System.IO.Path]::GetFullPath($OutFile)
$parentDir = [System.IO.Path]::GetDirectoryName($fullOut)
if ($parentDir -and -not (Test-Path -LiteralPath $parentDir)) {
    [void](New-Item -ItemType Directory -Path $parentDir -Force)
}
$fileExisted = Test-Path -LiteralPath $fullOut
$stream = $null
if ($fresh -or -not $fileExisted) {
    if (-not $fresh) {
        # Manifest claims chunks are done but the data file is gone: nothing
        # on disk matches those hashes, so demote them back to missing.
        foreach ($c in $chunks) {
            if ($c.state -eq "done") { $c.state = "missing"; $c.sha256 = $null }
        }
    }
    $stream = [System.IO.File]::Open($fullOut, [System.IO.FileMode]::Create, [System.IO.FileAccess]::ReadWrite)
} else {
    $stream = [System.IO.File]::Open($fullOut, [System.IO.FileMode]::OpenOrCreate, [System.IO.FileAccess]::ReadWrite)
}
$stream.SetLength($totalSize)

$anyPending = $false
foreach ($c in $chunks) { if ($c.state -ne "done") { $anyPending = $true } }
if ($anyPending) { $manifest.complete_sha256 = $null }
Save-Manifest $manifest $manifestPath

# ---------------- 5. Fetch every missing/bad chunk ----------------
try {
    for ($idx = 0; $idx -lt $chunks.Count; $idx++) {
        $chunk = $chunks[$idx]
        if ($chunk.state -eq "done") { continue }
        $chunk.attempts = [int]$chunk.attempts + 1
        $off = [long]$chunk.offset
        $len = [long]$chunk.len

        $res = Invoke-Fastboot @("oem", "ramoops-hex", "$off", "$len")
        $reason = ""
        $bytes = $null
        $hexLines = New-Object System.Collections.ArrayList
        foreach ($line in $res.Lines) {
            if ($line -match '^\s*\(bootloader\)\s*([0-9a-fA-F]+)\s*$') {
                [void]$hexLines.Add($Matches[1])
            } elseif ($line -match '^\s*([0-9a-fA-F]+)\s*$') {
                [void]$hexLines.Add($Matches[1])
            }
        }
        $resText = ($res.Lines -join "`n")
        $ec = $res.ExitCode
        if (-not ($null -eq $ec -or $ec -eq 0)) {
            $reason = "fastboot exit code $ec"
        } elseif ($resText -match 'FAILED') {
            $reason = "bootloader reported FAILED"
        } elseif ($resText -notmatch 'OKAY') {
            $reason = "no OKAY line in output"
        } else {
            $expLines = [int][Math]::Ceiling($len / 28.0)
            if ($len -gt 0 -and $hexLines.Count -ne $expLines) {
                $reason = ("expected {0} hex lines, got {1}" -f $expLines, $hexLines.Count)
            } else {
                $lastLen = if (($len % 28) -eq 0) { 56 } else { ($len % 28) * 2 }
                for ($li = 0; $li -lt $hexLines.Count -and $reason -eq ""; $li++) {
                    $want = if ($li -lt ($hexLines.Count - 1)) { 56 } else { $lastLen }
                    if ($hexLines[$li].Length -ne $want) {
                        $reason = ("hex line {0} has {1} chars, expected {2}" -f $li, $hexLines[$li].Length, $want)
                    }
                }
                if ($reason -eq "") {
                    $hexAll = ($hexLines.ToArray() -join "")
                    if (($hexAll.Length % 2) -ne 0) {
                        $reason = "total hex length is odd"
                    } else {
                        $bytes = New-Object byte[] ([int]$len)
                        for ($bi = 0; $bi -lt $len; $bi++) {
                            $bytes[$bi] = [Convert]::ToByte($hexAll.Substring($bi * 2, 2), 16)
                        }
                        if ($bytes.Length -ne $len) {
                            $reason = ("decoded {0} bytes, expected {1}" -f $bytes.Length, $len)
                            $bytes = $null
                        }
                    }
                }
            }
        }

        if ($null -ne $bytes) {
            [void]$stream.Seek($off, [System.IO.SeekOrigin]::Begin)
            $stream.Write($bytes, 0, [int]$bytes.Length)
            $stream.Flush()
            $chunk.sha256 = Get-ChunkSha256 $bytes
            $chunk.state = "done"
        } else {
            $chunk.state = "bad"
            $chunk.sha256 = $null
            Write-Warning ("chunk {0} off=0x{1:x} len={2} attempt {3} failed: {4} (continuing)" -f $idx, $off, $len, $chunk.attempts, $reason)
        }
        Save-Manifest $manifest $manifestPath
    }
} finally {
    if ($null -ne $stream) { $stream.Dispose() }
}

# ---------------- 7. Finish: verify completeness, hash, exit code ----------------
$doneCount = 0
$badCount = 0
foreach ($c in $chunks) {
    if ($c.state -eq "done") { $doneCount++ }
    elseif ($c.state -eq "bad") { $badCount++ }
}
if ($doneCount -eq $chunks.Count) {
    $completeHash = (Get-FileHash -LiteralPath $OutFile -Algorithm SHA256).Hash.ToLower()
    $manifest.complete_sha256 = $completeHash
    Save-Manifest $manifest $manifestPath
    Write-Output ("OK {0} ({1} bytes) sha256={2}" -f $OutFile, $totalSize, $completeHash)
    exit 0
}
$manifest.complete_sha256 = $null
Save-Manifest $manifest $manifestPath
Write-Output ("INCOMPLETE {0}: DONE {1}/{2} bad={3} missing={4}; re-run to resume (manifest: {5})" -f `
    $OutFile, $doneCount, $chunks.Count, $badCount, ($chunks.Count - $doneCount - $badCount), $manifestPath)
exit 1
