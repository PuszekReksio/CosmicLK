# Full-fidelity pstore extraction: asks the bootloader for
# "oem ramoops-hex [off] [bytes]" (28 bytes per INFO line, hex encoded)
# and reassembles the exact bytes on this host. No text mangling,
# no 56-char wrapping losses -- the output is a byte-exact copy of
# the reserved pstore region in DRAM.
#
# Usage:
#   .\scripts\extract_ramoops.ps1                        # whole region -> ramoops.bin
#   .\scripts\extract_ramoops.ps1 -OutFile dump.bin -Offset 524288 -Size 262144
param(
    [string]$OutFile = "ramoops.bin",
    [long]$Offset = 0,
    [long]$Size = 0
)

$ErrorActionPreference = "Continue"

$fbArgs = @("oem", "ramoops-hex")
if ($Size -gt 0) { $fbArgs += @("$Offset", "$Size") }
elseif ($Offset -gt 0) { $fbArgs += @("$Offset") }

$ms = New-Object System.IO.MemoryStream
& fastboot @fbArgs 2>&1 | ForEach-Object {
    $line = "$_"
    if ($line -match '\(bootloader\) ((?:[0-9a-f]{2})+)\s*$') {
        $hex = $Matches[1]
        for ($i = 0; $i -lt $hex.Length; $i += 2) {
            $ms.WriteByte([Convert]::ToByte($hex.Substring($i, 2), 16))
        }
    } elseif ($line -match 'FAILED') {
        Write-Warning "bootloader: $line"
    }
}

[System.IO.File]::WriteAllBytes($OutFile, $ms.ToArray())
Write-Output ("wrote {0} bytes to {1}" -f $ms.Length, $OutFile)
