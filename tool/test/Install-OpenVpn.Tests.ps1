# Pester 5 tests of tool/Install-OpenVpn.ps1. Windows only (Authenticode,
# ADSI). Nothing is installed and no group is changed: msiexec and the group
# functions are mocked; the real calls are read-only.

BeforeAll {
    $script:ScriptPath = Join-Path $PSScriptRoot '..\Install-OpenVpn.ps1'
    . $script:ScriptPath

    function New-TestMsi([string] $Content = 'not an OpenVPN MSI') {
        $path = Join-Path $TestDrive ("{0}.msi" -f [guid]::NewGuid())
        [IO.File]::WriteAllText($path, $Content)
        return $path
    }

    function Get-TestSha256([string] $Path) {
        return (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant()
    }

    function New-SignatureStub([string] $Status, [string] $Signer) {
        $certificate = $null
        if ($Signer) {
            $certificate = [pscustomobject]@{ Subject = "CN=$Signer" }
            $certificate | Add-Member -MemberType ScriptMethod -Name GetNameInfo -Value ({
                    param($type, $forIssuer) $Signer
                }.GetNewClosure())
        }
        return [pscustomobject]@{
            Status            = $Status
            StatusMessage     = "stub $Status"
            SignerCertificate = $certificate
        }
    }

    # A verified MSI (hash given explicitly, signature mocked as OpenVPN's).
    function Get-GoodArguments {
        $msi = New-TestMsi
        return @{
            MsiPath        = $msi
            Architecture   = 'x64'
            ExpectedSha256 = (Get-TestSha256 $msi)
            LogPath        = (Join-Path $TestDrive 'msiexec.log')
        }
    }

    function Invoke-ScriptProcess([string[]] $Arguments) {
        $shell = (Get-Process -Id $PID).Path
        $null = & $shell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $script:ScriptPath @Arguments
        return $LASTEXITCODE
    }
}

Describe 'Pinned MSIs' {
    It 'pins OpenVPN 2.7.8 I002 for <_>' -ForEach @('x64', 'arm64') {
        $pin = $script:PinnedMsi[$_]
        $pin.Sha256 | Should -Match '^[0-9a-f]{64}$'
        $pin.File | Should -Match '^OpenVPN-2\.7\.8-I002-(amd64|arm64)\.msi$'
    }

    It 'has a different hash per architecture' {
        $script:PinnedMsi.x64.Sha256 | Should -Not -Be $script:PinnedMsi.arm64.Sha256
    }
}

Describe 'Arguments' {
    BeforeAll {
        Mock Invoke-Msiexec { 0 }
        Mock Test-IsElevated { $true }
    }

    It 'requires -MsiPath' {
        Invoke-OpenVpnInstall -Architecture x64 | Should -Be 2
    }

    It 'refuses a missing MSI' {
        Invoke-OpenVpnInstall -MsiPath (Join-Path $TestDrive 'missing.msi') -Architecture x64 | Should -Be 2
    }

    It 'refuses an unknown architecture' {
        Invoke-OpenVpnInstall -MsiPath (New-TestMsi) -Architecture x86 | Should -Be 2
    }

    It 'refuses a malformed -ExpectedSha256' {
        Invoke-OpenVpnInstall -MsiPath (New-TestMsi) -Architecture x64 -ExpectedSha256 'abc' | Should -Be 2
    }

    It 'refuses an unknown user before touching the MSI' {
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'no-such-user-7f3a9c' | Should -Be 2
        Should -Invoke Invoke-Msiexec -Times 0 -Exactly
    }

    It 'resolves a SID, a well-known account and its name' {
        Resolve-UserSid 'S-1-5-4' | Should -Be 'S-1-5-4'
        $name = (New-Object Security.Principal.SecurityIdentifier('S-1-5-4')).Translate([Security.Principal.NTAccount]).Value
        Resolve-UserSid $name | Should -Be 'S-1-5-4'
    }
}

Describe 'SHA-256 check' {
    BeforeAll {
        Mock Invoke-Msiexec { 0 }
        Mock Test-IsElevated { $true }
        Mock Get-AuthenticodeSignature { New-SignatureStub 'Valid' 'OpenVPN Inc.' }
    }

    It 'hashes like Get-FileHash' {
        $msi = New-TestMsi 'some content'
        $stream = Open-MsiLocked $msi
        try {
            Get-StreamSha256 $stream | Should -Be (Get-TestSha256 $msi)
        }
        finally {
            $stream.Dispose()
        }
    }

    It 'refuses a file that is not the pinned <_> MSI' -ForEach @('x64', 'arm64') {
        Invoke-OpenVpnInstall -MsiPath (New-TestMsi) -Architecture $_ | Should -Be 4
        Should -Invoke Get-AuthenticodeSignature -Times 0 -Exactly
        Should -Invoke Invoke-Msiexec -Times 0 -Exactly
    }

    It 'refuses a file that does not match -ExpectedSha256' {
        $arguments = Get-GoodArguments
        $arguments.ExpectedSha256 = '0' * 64
        Invoke-OpenVpnInstall @arguments | Should -Be 4
        Should -Invoke Invoke-Msiexec -Times 0 -Exactly
    }

    It 'accepts -ExpectedSha256 in upper case' {
        $arguments = Get-GoodArguments
        $arguments.ExpectedSha256 = $arguments.ExpectedSha256.ToUpperInvariant()
        Invoke-OpenVpnInstall @arguments | Should -Be 0
    }

    It 'refuses through the real script, with exit code 4' {
        Invoke-ScriptProcess @('-MsiPath', (New-TestMsi), '-Architecture', 'x64') | Should -Be 4
    }

    It 'keeps the MSI from being changed while it is open' {
        $msi = New-TestMsi
        $stream = Open-MsiLocked $msi
        try {
            { [IO.File]::WriteAllText($msi, 'swapped') } | Should -Throw
            { Remove-Item -LiteralPath $msi -ErrorAction Stop } | Should -Throw
        }
        finally {
            $stream.Dispose()
        }
        Get-Content -LiteralPath $msi -Raw | Should -Be 'not an OpenVPN MSI'
    }
}

Describe 'Authenticode check' {
    BeforeAll {
        Mock Invoke-Msiexec { 0 }
        Mock Test-IsElevated { $true }
    }

    It 'refuses a signature with status <_>' -ForEach @('NotSigned', 'HashMismatch', 'NotTrusted', 'UnknownError') {
        $mockedStatus = $_
        Mock Get-AuthenticodeSignature { New-SignatureStub $mockedStatus 'OpenVPN Inc.' }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments | Should -Be 5
        Should -Invoke Invoke-Msiexec -Times 0 -Exactly
    }

    It 'refuses a valid signature from another signer' {
        Mock Get-AuthenticodeSignature { New-SignatureStub 'Valid' 'Evil Corp' }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments | Should -Be 5
        Should -Invoke Invoke-Msiexec -Times 0 -Exactly
    }

    It 'refuses a valid signature without a signer certificate' {
        Mock Get-AuthenticodeSignature { New-SignatureStub 'Valid' $null }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments | Should -Be 5
    }

    It 'accepts a valid signature from OpenVPN Inc.' {
        Mock Get-AuthenticodeSignature { New-SignatureStub 'Valid' 'OpenVPN Inc.' }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments | Should -Be 0
        Should -Invoke Invoke-Msiexec -Times 1 -Exactly
    }

    It 'refuses a file that is not a signed MSI (real check)' {
        # Not an MSI at all: the MSI trust provider answers UnknownError.
        Get-SignatureProblem (New-TestMsi) | Should -Match '^signature status is '
    }

    It 'still reads the signature of a locked file (real check)' {
        # An unsigned script, which Authenticode reads as NotSigned: the
        # status shows that the lock did not stop the check from opening it.
        $file = Join-Path $TestDrive 'unsigned.ps1'
        [IO.File]::WriteAllText($file, "'unsigned'")
        $stream = Open-MsiLocked $file
        try {
            Get-SignatureProblem $file | Should -Match 'NotSigned'
        }
        finally {
            $stream.Dispose()
        }
    }

    It 'refuses a file signed by Microsoft (real check)' {
        Get-SignatureProblem "$env:SystemRoot\System32\msiexec.exe" | Should -Not -BeNullOrEmpty
    }
}

Describe 'msiexec' {
    BeforeAll {
        Mock Get-AuthenticodeSignature { New-SignatureStub 'Valid' 'OpenVPN Inc.' }
        Mock Test-IsElevated { $true }
    }

    It 'builds a silent command line with a log and the features' {
        Get-MsiexecArgumentList 'C:\Setup Files\OpenVPN.msi' 'C:\Temp\ovpn.log' | Should -Be @(
            '/i', '"C:\Setup Files\OpenVPN.msi"',
            '/qn',
            '/norestart',
            '/l*v', '"C:\Temp\ovpn.log"',
            'ADDLOCAL=OpenVPN,Drivers,Drivers.OvpnDco,Drivers.TAPWindows6'
        )
    }

    It 'passes the MSI and the log to msiexec' {
        Mock Invoke-Msiexec { 0 }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments | Should -Be 0
        $msi = $arguments.MsiPath
        $log = $arguments.LogPath
        Should -Invoke Invoke-Msiexec -Times 1 -Exactly -ParameterFilter {
            ($ArgumentList -join ' ') -eq "/i `"$msi`" /qn /norestart /l*v `"$log`" ADDLOCAL=OpenVPN,Drivers,Drivers.OvpnDco,Drivers.TAPWindows6"
        }
    }

    It 'maps msiexec <Code> to <Expected>' -ForEach @(
        @{ Code = 0; Expected = 0 }
        @{ Code = 3010; Expected = 3010 }
        @{ Code = 1641; Expected = 3010 }
        @{ Code = 1603; Expected = 6 }
        @{ Code = 1618; Expected = 6 }
    ) {
        $mockedExitCode = $Code
        Mock Invoke-Msiexec { $mockedExitCode }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments | Should -Be $Expected
    }

    It 'requires elevation' {
        Mock Test-IsElevated { $false }
        Mock Invoke-Msiexec { 0 }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments | Should -Be 3
        Should -Invoke Invoke-Msiexec -Times 0 -Exactly
    }

    It 'does not change the group when msiexec fails' {
        Mock Invoke-Msiexec { 1603 }
        Mock Test-LocalGroup { $false }
        Mock New-LocalGroupEntry { }
        Mock Add-LocalGroupMemberEntry { }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' | Should -Be 6
        Should -Invoke New-LocalGroupEntry -Times 0 -Exactly
        Should -Invoke Add-LocalGroupMemberEntry -Times 0 -Exactly
    }
}

Describe '-WhatIf' {
    BeforeAll {
        Mock Get-AuthenticodeSignature { New-SignatureStub 'Valid' 'OpenVPN Inc.' }
        Mock Test-IsElevated { $false }
        Mock Invoke-Msiexec { 0 }
        Mock Get-OvpnAdminGroupName { $null }
        Mock Test-LocalGroup { $false }
        Mock Test-LocalGroupMember { $false }
        Mock New-LocalGroupEntry { }
        Mock Add-LocalGroupMemberEntry { }
    }

    It 'checks the MSI but installs nothing and changes no group, even when not elevated' {
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' -WhatIf | Should -Be 0
        Should -Invoke Get-AuthenticodeSignature -Times 1 -Exactly
        Should -Invoke Invoke-Msiexec -Times 0 -Exactly
        Should -Invoke New-LocalGroupEntry -Times 0 -Exactly
        Should -Invoke Add-LocalGroupMemberEntry -Times 0 -Exactly
        Test-Path -LiteralPath $arguments.LogPath | Should -BeFalse
    }

    It 'still refuses a bad MSI' {
        Invoke-OpenVpnInstall -MsiPath (New-TestMsi) -Architecture arm64 -WhatIf | Should -Be 4
    }

    It 'changes nothing through the real script' {
        # The test file fails the pinned hash (4) before any change.
        Invoke-ScriptProcess @('-MsiPath', (New-TestMsi), '-Architecture', 'x64', '-WhatIf') | Should -Be 4
    }
}

Describe 'OpenVPN administrators group' {
    BeforeAll {
        Mock Get-AuthenticodeSignature { New-SignatureStub 'Valid' 'OpenVPN Inc.' }
        Mock Test-IsElevated { $true }
        Mock Invoke-Msiexec { 0 }
        Mock New-LocalGroupEntry { }
        Mock Add-LocalGroupMemberEntry { }
    }

    It 'leaves the group alone without -User' {
        Mock Test-LocalGroup { $false }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments | Should -Be 0
        Should -Invoke Test-LocalGroup -Times 0 -Exactly
        Should -Invoke New-LocalGroupEntry -Times 0 -Exactly
        Should -Invoke Add-LocalGroupMemberEntry -Times 0 -Exactly
    }

    It 'creates the default group when it is missing and adds the user' {
        Mock Get-OvpnAdminGroupName { $null }
        Mock Test-LocalGroup { $false }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' | Should -Be 0
        Should -Invoke New-LocalGroupEntry -Times 1 -Exactly -ParameterFilter { $Name -eq 'OpenVPN Administrators' }
        Should -Invoke Add-LocalGroupMemberEntry -Times 1 -Exactly -ParameterFilter {
            $Name -eq 'OpenVPN Administrators' -and $Sid -eq 'S-1-5-4'
        }
    }

    It 'uses the group named by ovpn_admin_group' {
        Mock Get-OvpnAdminGroupName { 'Custom VPN Admins' }
        Mock Test-LocalGroup { $false }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' | Should -Be 0
        Should -Invoke New-LocalGroupEntry -Times 1 -Exactly -ParameterFilter { $Name -eq 'Custom VPN Admins' }
    }

    It 'prefers -GroupName to ovpn_admin_group' {
        Mock Get-OvpnAdminGroupName { 'Custom VPN Admins' }
        Mock Test-LocalGroup { $false }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' -GroupName 'My Group' | Should -Be 0
        Should -Invoke New-LocalGroupEntry -Times 1 -Exactly -ParameterFilter { $Name -eq 'My Group' }
        Should -Invoke Get-OvpnAdminGroupName -Times 0 -Exactly
    }

    It 'only adds the user when the group exists' {
        Mock Get-OvpnAdminGroupName { $null }
        Mock Test-LocalGroup { $true }
        Mock Test-LocalGroupMember { $false }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' | Should -Be 0
        Should -Invoke New-LocalGroupEntry -Times 0 -Exactly
        Should -Invoke Add-LocalGroupMemberEntry -Times 1 -Exactly
    }

    It 'does nothing when the user is already a member' {
        Mock Get-OvpnAdminGroupName { $null }
        Mock Test-LocalGroup { $true }
        Mock Test-LocalGroupMember { $true }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' | Should -Be 0
        Should -Invoke New-LocalGroupEntry -Times 0 -Exactly
        Should -Invoke Add-LocalGroupMemberEntry -Times 0 -Exactly
    }

    It 'returns 7 when the user cannot be added' {
        Mock Get-OvpnAdminGroupName { $null }
        Mock Test-LocalGroup { $true }
        Mock Test-LocalGroupMember { $false }
        Mock Add-LocalGroupMemberEntry { throw 'Access is denied.' }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' | Should -Be 7
    }

    It 'keeps 3010 when the group step succeeds after a restart request' {
        Mock Invoke-Msiexec { 3010 }
        Mock Get-OvpnAdminGroupName { $null }
        Mock Test-LocalGroup { $true }
        Mock Test-LocalGroupMember { $false }
        $arguments = Get-GoodArguments
        Invoke-OpenVpnInstall @arguments -User 'S-1-5-4' | Should -Be 3010
        Should -Invoke Add-LocalGroupMemberEntry -Times 1 -Exactly
    }

    It 'reads the local groups through ADSI without changing them (real check)' {
        Test-LocalGroup 'no-such-group-7f3a9c' | Should -BeFalse
        $administrators = (New-Object Security.Principal.SecurityIdentifier('S-1-5-32-544')).Translate([Security.Principal.NTAccount]).Value.Split('\')[-1]
        Test-LocalGroup $administrators | Should -BeTrue
        Test-LocalGroupMember $administrators 'S-1-5-4' | Should -BeFalse
    }

    It 'reads ovpn_admin_group without failing when OpenVPN is absent (real check)' {
        { Get-OvpnAdminGroupName } | Should -Not -Throw
    }
}
