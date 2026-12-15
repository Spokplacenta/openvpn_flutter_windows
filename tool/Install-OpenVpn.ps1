#Requires -Version 5.1
<#
.SYNOPSIS
Installs the official OpenVPN 2.7 MSI that an app ships, after checking it,
and lets a user start connections through the OpenVPN Interactive Service.

.DESCRIPTION
Optional helper for the installer of an app that uses openvpn_flutter_windows.
Nothing in the plugin requires it. It downloads nothing: the app ships the
official MSI and passes its path.

Run it elevated (the app's installer usually is). In order, it:

 1. checks the MSI's SHA-256 against the value pinned below for the
    architecture (or against -ExpectedSha256), and refuses any other file;
 2. checks its Authenticode signature: status Valid, signer "OpenVPN Inc.";
 3. installs it without UI:
      msiexec /i <msi> /qn /norestart /l*v <log>
              ADDLOCAL=OpenVPN,Drivers,Drivers.OvpnDco,Drivers.TAPWindows6
    "OpenVPN" holds openvpn.exe and the Interactive Service
    (OpenVPNServiceInteractive); the GUI, the legacy service and EasyRSA are
    not installed;
 4. with -User, creates the local group named by OpenVPN's ovpn_admin_group
    setting ("OpenVPN Administrators" by default) if it is missing, and adds
    the user to it. The Interactive Service only starts a configuration from
    outside OpenVPN's config folder (the plugin's data folder) for members of
    that group. The membership takes effect at once, without a new session.

The MSI stays open for reading, with writes and deletion denied, from the
hash check until msiexec ends, so it cannot be swapped in between.

With -WhatIf, steps 1 and 2 still run (they only read the MSI) and steps 3 and
4 are only described: nothing is installed or changed.

Pinned MSIs, OpenVPN 2.7.8 I002, from https://build.openvpn.net/downloads/releases/
(the files linked from https://openvpn.net/community-downloads/). Each SHA-256
below was computed from a file whose detached GPG signature
(<file>.asc, same folder) verifies with the OpenVPN release key
"OpenVPN - Security Mailing List <security@openvpn.net>", primary key
F554 A368 7412 CFFE BDEF  E0A3 12F5 F7B4 2F2B 01E7, signing subkey
33DA 8C9E AE0E AE8C 7317  2C10 822F 6DF0 96D0 4874 (signatures made
2026-10-22). OpenVPN publishes GPG signatures, not checksum files, for its
MSIs.

.PARAMETER MsiPath
Path of the official OpenVPN MSI shipped by the app.

.PARAMETER Architecture
x64 or arm64: selects the pinned SHA-256. Use the MSI that matches Windows'
architecture (amd64 for x64).

.PARAMETER User
Optional. Account to add to the OpenVPN administrators group: "DOMAIN\name",
"name" (local account), "INTERACTIVE" or a SID ("S-1-5-..."). An elevated
installer often runs as another account than the one who will use the app:
pass the target user explicitly, do not rely on %USERNAME%. Without -User,
no group is created or changed.

.PARAMETER GroupName
Optional. Group to use instead of OpenVPN's ovpn_admin_group setting
(HKLM\SOFTWARE\OpenVPN, read after the installation).

.PARAMETER ExpectedSha256
Optional. SHA-256 (64 hex digits) to require instead of the pinned one, for
another OpenVPN 2.7 MSI. The Authenticode check still applies.

.PARAMETER LogPath
Optional. msiexec's verbose log. Default:
%TEMP%\openvpn-install-<yyyyMMdd-HHmmss>.log

.OUTPUTS
Exit codes:
     0  done (with -WhatIf: checks passed, nothing changed)
     1  unexpected error
     2  invalid argument (missing MSI, bad -ExpectedSha256, unknown -User)
     3  not elevated
     4  SHA-256 mismatch: refused, nothing installed
     5  Authenticode signature not valid or not from "OpenVPN Inc.":
        refused, nothing installed
     6  msiexec failed (its code and the log path are printed)
     7  the group could not be created or the user not added
  3010  done, Windows must restart to finish (msiexec 3010 or 1641)

.EXAMPLE
powershell.exe -NoProfile -ExecutionPolicy Bypass -File Install-OpenVpn.ps1 -MsiPath .\OpenVPN-2.7.8-I002-amd64.msi -Architecture x64 -User "PC01\alice"

.EXAMPLE
powershell.exe -NoProfile -ExecutionPolicy Bypass -File Install-OpenVpn.ps1 -MsiPath .\OpenVPN-2.7.8-I002-arm64.msi -Architecture arm64 -WhatIf
#>
[CmdletBinding(SupportsShouldProcess = $true)]
param(
    [string] $MsiPath,
    [string] $Architecture,
    [string] $User,
    [string] $GroupName,
    [string] $ExpectedSha256,
    [string] $LogPath
)

Set-StrictMode -Version 3.0

# SHA-256 of the official MSIs, see the description above for the source.
$script:PinnedMsi = @{
    x64   = @{
        File   = 'OpenVPN-2.7.8-I002-amd64.msi'
        Sha256 = '33104dd02c48cba172612882b1af6276422b1b4340d4c9c84dd2afb4b356fe9f'
    }
    arm64 = @{
        File   = 'OpenVPN-2.7.8-I002-arm64.msi'
        Sha256 = 'abbbc6337d5770639154c9baa8673640a005a0ec829856c2565fd5d84481f12f'
    }
}
$script:ExpectedSigner = 'OpenVPN Inc.'
$script:DefaultGroupName = 'OpenVPN Administrators'
$script:Features = 'OpenVPN,Drivers,Drivers.OvpnDco,Drivers.TAPWindows6'

$script:ExitCode = @{
    Ok              = 0
    Unexpected      = 1
    InvalidArgument = 2
    NotElevated     = 3
    HashMismatch    = 4
    BadSignature    = 5
    MsiexecFailed   = 6
    GroupFailed     = 7
    RebootRequired  = 3010
}

function Write-Step([string] $Message) {
    Write-Host "[Install-OpenVpn] $Message"
}

function Write-Failure([string] $Message) {
    # Plain text on stdout too, so an installer that captures it sees why.
    Write-Host "[Install-OpenVpn] ERROR: $Message"
}

function Test-IsElevated {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

# Opens the file for reading and denies writes and deletion to everyone until
# the stream is closed.
function Open-MsiLocked([string] $Path) {
    return [IO.File]::Open($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
}

function Get-StreamSha256([IO.Stream] $Stream) {
    $Stream.Position = 0
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $bytes = $sha.ComputeHash($Stream)
    }
    finally {
        $sha.Dispose()
    }
    return -join ($bytes | ForEach-Object { $_.ToString('x2') })
}

# Returns $null when the signature is acceptable, or the reason it is not.
function Get-SignatureProblem([string] $Path) {
    $signature = Get-AuthenticodeSignature -FilePath $Path
    if ($signature.Status -ne 'Valid') {
        return "signature status is $($signature.Status): $($signature.StatusMessage)"
    }
    $certificate = $signature.SignerCertificate
    if ($null -eq $certificate) {
        return 'no signer certificate'
    }
    $signer = $certificate.GetNameInfo([Security.Cryptography.X509Certificates.X509NameType]::SimpleName, $false)
    if ($signer -cne $script:ExpectedSigner) {
        return "signer is '$signer', expected '$($script:ExpectedSigner)'"
    }
    return $null
}

function Get-MsiexecArgumentList([string] $Msi, [string] $Log) {
    return @(
        '/i', "`"$Msi`"",
        '/qn',
        '/norestart',
        '/l*v', "`"$Log`"",
        "ADDLOCAL=$($script:Features)"
    )
}

function Invoke-Msiexec([string[]] $ArgumentList) {
    $process = Start-Process -FilePath "$env:SystemRoot\System32\msiexec.exe" `
        -ArgumentList $ArgumentList -Wait -PassThru -WindowStyle Hidden
    return $process.ExitCode
}

# OpenVPN's ovpn_admin_group setting, in the 64-bit registry view even from a
# 32-bit PowerShell (as started by a 32-bit installer).
function Get-OvpnAdminGroupName {
    $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey(
        [Microsoft.Win32.RegistryHive]::LocalMachine,
        [Microsoft.Win32.RegistryView]::Registry64)
    try {
        $key = $base.OpenSubKey('SOFTWARE\OpenVPN')
        if ($null -eq $key) { return $null }
        try {
            $value = $key.GetValue('ovpn_admin_group')
            if ([string]::IsNullOrWhiteSpace([string]$value)) { return $null }
            return [string]$value
        }
        finally {
            $key.Dispose()
        }
    }
    finally {
        $base.Dispose()
    }
}

function Resolve-UserSid([string] $Name) {
    if ($Name -match '^S-1-[0-9-]+$') {
        return (New-Object Security.Principal.SecurityIdentifier($Name)).Value
    }
    $account = New-Object Security.Principal.NTAccount($Name)
    return $account.Translate([Security.Principal.SecurityIdentifier]).Value
}

# Local groups through ADSI (WinNT provider): it works in 32-bit and 64-bit
# PowerShell, unlike the LocalAccounts module, and needs no output parsing,
# unlike net.exe.
function Get-LocalComputerEntry {
    return [ADSI]"WinNT://$env:COMPUTERNAME,computer"
}

function Test-LocalGroup([string] $Name) {
    try {
        $null = (Get-LocalComputerEntry).Children.Find($Name, 'group')
        return $true
    }
    catch {
        return $false
    }
}

function New-LocalGroupEntry([string] $Name) {
    $group = (Get-LocalComputerEntry).Create('group', $Name)
    $group.Put('Description', 'Members can start OpenVPN with any configuration through the OpenVPN Interactive Service.')
    $group.SetInfo()
}

function Test-LocalGroupMember([string] $Name, [string] $Sid) {
    $group = (Get-LocalComputerEntry).Children.Find($Name, 'group')
    return [bool]$group.psbase.Invoke('IsMember', "WinNT://$Sid")
}

function Add-LocalGroupMemberEntry([string] $Name, [string] $Sid) {
    $group = (Get-LocalComputerEntry).Children.Find($Name, 'group')
    $null = $group.psbase.Invoke('Add', "WinNT://$Sid")
}

function Invoke-OpenVpnInstall {
    [CmdletBinding(SupportsShouldProcess = $true)]
    param(
        [string] $MsiPath,
        [string] $Architecture,
        [string] $User,
        [string] $GroupName,
        [string] $ExpectedSha256,
        [string] $LogPath
    )

    $codes = $script:ExitCode

    # Arguments.
    if ([string]::IsNullOrWhiteSpace($MsiPath)) {
        Write-Failure '-MsiPath is required.'
        return $codes.InvalidArgument
    }
    if (-not (Test-Path -LiteralPath $MsiPath -PathType Leaf)) {
        Write-Failure "MSI not found: $MsiPath"
        return $codes.InvalidArgument
    }
    $msi = (Resolve-Path -LiteralPath $MsiPath).ProviderPath
    if ($Architecture -notin @('x64', 'arm64')) {
        Write-Failure "-Architecture must be x64 or arm64, not '$Architecture'."
        return $codes.InvalidArgument
    }
    if ($ExpectedSha256) {
        if ($ExpectedSha256 -notmatch '^[0-9a-fA-F]{64}$') {
            Write-Failure '-ExpectedSha256 must be 64 hexadecimal digits.'
            return $codes.InvalidArgument
        }
        $expected = $ExpectedSha256.ToLowerInvariant()
        $expectedSource = '-ExpectedSha256'
    }
    else {
        $expected = $script:PinnedMsi[$Architecture].Sha256
        $expectedSource = "pinned $($script:PinnedMsi[$Architecture].File)"
    }
    $userSid = $null
    if ($User) {
        try {
            $userSid = Resolve-UserSid $User
        }
        catch {
            Write-Failure "unknown user '$User': $($_.Exception.Message)"
            return $codes.InvalidArgument
        }
    }
    if (-not $LogPath) {
        $LogPath = Join-Path ([IO.Path]::GetTempPath()) ("openvpn-install-{0}.log" -f (Get-Date -Format 'yyyyMMdd-HHmmss'))
    }

    $stream = $null
    try {
        # 1. SHA-256.
        $stream = Open-MsiLocked $msi
        $actual = Get-StreamSha256 $stream
        if ($actual -ne $expected) {
            Write-Failure "SHA-256 mismatch for $msi`n  expected $expected ($expectedSource)`n  actual   $actual`nRefused: nothing installed."
            return $codes.HashMismatch
        }
        Write-Step "SHA-256 OK ($expectedSource): $actual"

        # 2. Authenticode.
        $problem = Get-SignatureProblem $msi
        if ($problem) {
            Write-Failure "Authenticode check failed for ${msi}: $problem`nRefused: nothing installed."
            return $codes.BadSignature
        }
        Write-Step "Authenticode OK: signed by $($script:ExpectedSigner)"

        # 3. msiexec.
        $isWhatIf = [bool]$WhatIfPreference
        if (-not $isWhatIf -and -not (Test-IsElevated)) {
            Write-Failure 'run this script elevated (as administrator).'
            return $codes.NotElevated
        }
        $arguments = Get-MsiexecArgumentList $msi $LogPath
        $result = $codes.Ok
        if ($PSCmdlet.ShouldProcess($msi, "msiexec $($arguments -join ' ')")) {
            Write-Step "Installing: msiexec $($arguments -join ' ')"
            $msiexecCode = Invoke-Msiexec $arguments
            switch ($msiexecCode) {
                0 { Write-Step 'OpenVPN installed.' }
                { $_ -in 1641, 3010 } {
                    Write-Step "OpenVPN installed; Windows must restart to finish (msiexec $msiexecCode)."
                    $result = $codes.RebootRequired
                }
                default {
                    Write-Failure "msiexec failed with code $msiexecCode; log: $LogPath"
                    return $codes.MsiexecFailed
                }
            }
        }
    }
    finally {
        if ($stream) { $stream.Dispose() }
    }

    # 4. Group.
    if (-not $userSid) {
        Write-Step 'No -User: the OpenVPN administrators group is left as it is.'
        return $result
    }
    try {
        if ($GroupName) {
            $group = $GroupName
        }
        else {
            $group = Get-OvpnAdminGroupName
            if (-not $group) { $group = $script:DefaultGroupName }
        }
        if (-not (Test-LocalGroup $group)) {
            if ($PSCmdlet.ShouldProcess($group, 'Create local group')) {
                New-LocalGroupEntry $group
                Write-Step "Created local group '$group'."
            }
            $isMember = $false
        }
        else {
            $isMember = Test-LocalGroupMember $group $userSid
        }
        if ($isMember) {
            Write-Step "'$User' is already in '$group'."
        }
        elseif ($PSCmdlet.ShouldProcess($group, "Add '$User' ($userSid)")) {
            Add-LocalGroupMemberEntry $group $userSid
            Write-Step "Added '$User' to '$group'."
        }
    }
    catch {
        Write-Failure "group '$group': $($_.Exception.Message)"
        return $codes.GroupFailed
    }
    return $result
}

# Dot-sourced (by the tests): define the functions only.
if ($MyInvocation.InvocationName -eq '.') { return }

try {
    $code = Invoke-OpenVpnInstall @PSBoundParameters
}
catch {
    Write-Failure $_.Exception.Message
    $code = $script:ExitCode.Unexpected
}
exit $code
