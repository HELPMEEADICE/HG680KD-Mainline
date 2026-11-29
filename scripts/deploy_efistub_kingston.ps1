param([Parameter(Mandatory)][string] $Stage)

$ErrorActionPreference = 'Stop'
$Stage = (Resolve-Path -LiteralPath $Stage).Path
$deviceInstance = 'USB\VID_0951&PID_1666\08606E6B6610E391D717A12B'
$names = @('Image.efi', 'hi3798mv320-fiberhome-hg680kd-arm64.dtb', 'Startup.nsh')

function Get-KingstonRoot {
    $disks = @(Get-Disk | Where-Object {
        $_.BusType -eq 'USB' -and $_.FriendlyName -eq 'Kingston DataTraveler 3.0' -and
        ([string]$_.SerialNumber).Trim() -eq '0E8369016DE7' -and $_.Size -eq 62021173248 -and
        $_.PartitionStyle -eq 'MBR' -and $_.Signature -eq 0x5845bfeb -and
        !$_.IsSystem -and !$_.IsBoot -and $_.UniqueId -match '08606E6B6610E391D717A12B'
    })
    if ($disks.Count -ne 1) { throw 'Expected exactly one Round 3 Kingston test disk' }
    $parts = @(Get-Partition -DiskNumber $disks[0].Number)
    if ($parts.Count -ne 1 -or $parts[0].Offset -ne 1048576 -or $parts[0].Size -ne 62020124672 -or
        $parts[0].MbrType -ne 12 -or !$parts[0].DriveLetter -or
        ($parts[0] | Get-Volume).FileSystem -ne 'FAT32' -or
        (Get-PnpDevice -PresentOnly -InstanceId $deviceInstance).Status -ne 'OK') {
        throw 'Kingston USB identity or FAT32 partition layout mismatch'
    }
    return "$($parts[0].DriveLetter):\"
}

Start-Transcript -LiteralPath (Join-Path $Stage 'kingston-readback.txt')
try {
    $hashes = @{}
    foreach ($line in Get-Content -LiteralPath (Join-Path $Stage 'SHA256SUMS')) {
        if ($line -match '^([a-f0-9]{64})\s+(\S+)$') { $hashes[$Matches[2]] = $Matches[1] }
    }
    foreach ($name in $names) {
        if ((Get-FileHash -LiteralPath (Join-Path $Stage $name)).Hash -ne $hashes[$name]) {
            throw "Artifact SHA256 mismatch: $name"
        }
    }

    $media = Get-KingstonRoot
    Write-Host "Verified Kingston serial 0E8369016DE7, MBR 5845BFEB, FAT32 LBA 2048, mount $media"
    $destination = Join-Path $media 'EFI\Linux'
    New-Item -ItemType Directory -Force -Path $destination | Out-Null
    foreach ($name in $names) {
        if ((Get-KingstonRoot) -ne $media) { throw 'Kingston mount point changed' }
        $final = Join-Path $destination $name
        if (!(Test-Path -LiteralPath $final) -or (Get-FileHash -LiteralPath $final).Hash -ne $hashes[$name]) {
            $pending = Join-Path $destination (".$name.$([guid]::NewGuid().ToString('N')).pending")
            $inputStream = [IO.File]::OpenRead((Join-Path $Stage $name))
            try {
                $output = [IO.FileStream]::new($pending, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write,
                                             [IO.FileShare]::None, 1048576, [IO.FileOptions]::WriteThrough)
                try {
                    $inputStream.CopyTo($output)
                    $output.Flush($true)
                } finally { $output.Dispose() }
            } finally { $inputStream.Dispose() }
            if ((Get-FileHash -LiteralPath $pending).Hash -ne $hashes[$name]) {
                throw "Kingston staging readback failed: $name"
            }
            [IO.File]::Move($pending, $final, $true)
        }
        $actual = (Get-FileHash -LiteralPath $final).Hash.ToLowerInvariant()
        if ($actual -ne $hashes[$name]) { throw "Kingston final readback failed: $name" }
        Write-Host "$actual  $final"
    }

    Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
using System.Text;
public static class EfiStubKingstonPnp {
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Locate_DevNodeW(out uint devInst, string id, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Request_Device_EjectW(uint devInst, out int veto, StringBuilder name, uint capacity, uint flags);
}
'@
    [uint32] $node = 0
    $result = [EfiStubKingstonPnp]::CM_Locate_DevNodeW([ref]$node, $deviceInstance, 0)
    if ($result -ne 0) { throw "Kingston device lookup failed after write: $result" }
    [int] $veto = 0
    $name = [Text.StringBuilder]::new(512)
    $result = [EfiStubKingstonPnp]::CM_Request_Device_EjectW($node, [ref]$veto, $name, $name.Capacity, 0)
    if ($result -ne 0) { throw "Kingston eject veto $veto ($name), result $result" }
    Write-Host 'Kingston safely ejected'
} finally { Stop-Transcript }
