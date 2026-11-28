param(
    [Parameter(Mandatory)][string] $Stage,
    [Parameter(Mandatory)][string] $ExpectedWimSha256,
    [string] $ExpectedCurrentWimSha256 = 'e0e56ef4c1f10ef06b622db5f93672df78a6b82782612ff8ed4dee52feb12a56'
)

$ErrorActionPreference = 'Stop'
$baseline = 'e0e56ef4c1f10ef06b622db5f93672df78a6b82782612ff8ed4dee52feb12a56'
$serial = '0E8369016DE7'
$deviceInstance = 'USB\VID_0951&PID_1666\08606E6B6610E391D717A12B'

function Confirm-Kingston {
    $matches = @(Get-Disk | Where-Object {
        ([string]$_.SerialNumber).Trim() -eq $serial -and $_.BusType -eq 'USB' -and
        $_.FriendlyName -eq 'Kingston DataTraveler 3.0' -and $_.Size -eq 62021173248 -and
        $_.PartitionStyle -eq 'MBR' -and $_.Signature -eq 0x5845bfeb -and
        !$_.IsSystem -and !$_.IsBoot -and $_.UniqueId -match '08606E6B6610E391D717A12B'
    })
    if ($matches.Count -ne 1) { throw 'Expected one matching Kingston device' }
    $parts = @(Get-Partition -DiskNumber $matches[0].Number)
    if ($parts.Count -ne 1 -or $parts[0].Offset -ne 1048576 -or $parts[0].Size -ne 62020124672 -or
        $parts[0].MbrType -ne 12 -or !$parts[0].DriveLetter) { throw 'Kingston partition layout mismatch' }
    if (($parts[0] | Get-Volume).FileSystem -ne 'FAT32') { throw 'Kingston filesystem mismatch' }
    if ((Get-PnpDevice -PresentOnly -InstanceId $deviceInstance).Status -ne 'OK') { throw 'Kingston PnP identity mismatch' }
    $matches[0] | Format-List Number,FriendlyName,SerialNumber,Signature,UniqueId | Out-Host
    return "$($parts[0].DriveLetter):\"
}

function Confirm-File([string] $Path, [string] $SHA256) {
    if ((Get-FileHash -LiteralPath $Path).Hash -ne $SHA256) { throw "Hash mismatch: $Path" }
}

Start-Transcript -LiteralPath "$Stage/deploy-kingston.log"
try {
    $media = Confirm-Kingston
    $wim = Join-Path $media 'sources/boot.wim'
    $staged = Join-Path $media 'sources/boot.round3.pending'
    $rollback = Join-Path $media 'sources/boot.round2.rollback'
    if ((Test-Path -LiteralPath $staged) -or (Test-Path -LiteralPath $rollback)) {
        throw 'A prior Kingston deployment needs recovery before retrying'
    }
    Confirm-File $wim $ExpectedCurrentWimSha256
    Confirm-File "$Stage/boot.round2.wim" $baseline
    Confirm-File "$Stage/boot.wim" $ExpectedWimSha256
    Confirm-File (Join-Path $media 'EFI/Boot/BOOTAA64.EFI') '6a5aa7f0bcd53267ae551ebe0b667b4a60eb02535b52b53480173f0c2eb8c332'
    Confirm-File (Join-Path $media 'EFI/Microsoft/Boot/bootmgfw.efi') '6a5aa7f0bcd53267ae551ebe0b667b4a60eb02535b52b53480173f0c2eb8c332'
    Confirm-File (Join-Path $media 'EFI/Microsoft/Boot/BCD') '12565816577e0c7abfa9fb8162cdc93b04c4069e553ea943f1082b74bad0e41e'

    $imageStream = [IO.File]::OpenRead("$Stage/boot.wim")
    try {
        $output = [IO.FileStream]::new($staged, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write,
                                     [IO.FileShare]::None, 1048576, [IO.FileOptions]::WriteThrough)
        try {
            $imageStream.CopyTo($output)
            $output.Flush($true)
        } finally { $output.Dispose() }
    } finally { $imageStream.Dispose() }
    Confirm-File $staged $ExpectedWimSha256
    if ((Confirm-Kingston) -ne $media) { throw 'Kingston mount point changed' }
    Move-Item -LiteralPath $wim -Destination $rollback
    try {
        Move-Item -LiteralPath $staged -Destination $wim
        Confirm-File $wim $ExpectedWimSha256
    } catch {
        if (Test-Path -LiteralPath $wim) { Move-Item -LiteralPath $wim -Destination $staged }
        Move-Item -LiteralPath $rollback -Destination $wim
        throw
    }
    Remove-Item -LiteralPath $rollback
    Get-Item -LiteralPath $wim | Format-List FullName,Length
    Get-FileHash -LiteralPath $wim | Format-List Hash

    Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
using System.Text;
public static class KingstonPnp {
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Locate_DevNodeW(out uint devInst, string id, uint flags);
    [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
    public static extern int CM_Request_Device_EjectW(uint devInst, out int veto, StringBuilder name, uint capacity, uint flags);
}
'@
    [uint32] $node = 0
    $result = [KingstonPnp]::CM_Locate_DevNodeW([ref]$node, $deviceInstance, 0)
    if ($result -ne 0) { throw "Kingston device lookup failed after write: $result" }
    [int] $veto = 0
    $name = [Text.StringBuilder]::new(512)
    $result = [KingstonPnp]::CM_Request_Device_EjectW($node, [ref]$veto, $name, $name.Capacity, 0)
    if ($result -ne 0) { throw "Kingston eject veto $veto ($name), result $result" }
    'EJECTED'
} catch {
    Write-Host $_
    exit 1
} finally { Stop-Transcript }
