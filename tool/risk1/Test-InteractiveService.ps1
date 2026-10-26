<#
.SYNOPSIS
  Risk n°1 probe: what does the OpenVPN 2.7 Interactive Service accept from
  a standard (non-administrator) user?

.DESCRIPTION
  Opens \\.\pipe\openvpn\service, sends the startup message (working
  directory, command-line options, stdin) the way openvpn_flutter_windows
  will, and prints the service's answer, success or error.

  On success, openvpn.exe stops on --management-hold before connecting
  anywhere; the script then talks to the management interface (version,
  state), optionally releases the hold, checks whether closing the service
  pipe stops openvpn.exe, and finally stops it with "signal SIGTERM".

  Nothing is installed and nothing is written outside the chosen config
  folder and %TEMP%. Run it as the standard user, not elevated.

.PARAMETER Case
  AppDir        config in %LOCALAPPDATA%\OpenVpnFlutterWindowsRisk1 (default)
  UserConfig    config in %USERPROFILE%\OpenVPN\config (OpenVPN GUI's user folder)
  GlobalDir     config directly in config_dir (HKLM\SOFTWARE\OpenVPN), e.g.
                C:\Program Files\OpenVPN\config\ ; an administrator must copy
                the file there first (the script prints the command)
  GlobalSubdir  config in <config_dir>\openvpn_flutter_windows_risk1\, a folder
                an installer would create and make writable for users
  Stdin         --config stdin, configuration sent as the stdin field
  DeniedOption  no config, a non-whitelisted option (--dev tun): control case
  Custom        use -ConfigDir or -ConfigFile

.PARAMETER ConfigDir
  Folder where the test configuration is written (Custom case, or to
  override the case's folder).

.PARAMETER ConfigFile
  Existing .ovpn file to use instead of the generated test configuration.

.PARAMETER WorkingDir
  Working directory sent to the service; defaults to the config folder.

.PARAMETER ManagementPort
  Port of the management interface on 127.0.0.1; random by default.

.PARAMETER ManagementPasswordFile
  Also protect the management interface with a password file written in
  %TEMP% (tests "--management 127.0.0.1 <port> <file>").

.PARAMETER ExtraOptions
  Options appended to the command line, e.g. '--pull-filter ignore route'.

.PARAMETER ReleaseHold
  After the checks, release the hold and follow >STATE: lines for
  -ObserveSeconds (dummy credentials; the remote 192.0.2.1 never answers).

.PARAMETER ObserveSeconds
  How long to keep reading the service pipe and the management interface.

.EXAMPLE
  .\Test-InteractiveService.ps1 -Case AppDir
.EXAMPLE
  .\Test-InteractiveService.ps1 -Case GlobalSubdir -ManagementPasswordFile -ReleaseHold
#>
[CmdletBinding()]
param(
    [ValidateSet('AppDir', 'UserConfig', 'GlobalDir', 'GlobalSubdir', 'Stdin', 'DeniedOption', 'Custom')]
    [string] $Case = 'AppDir',
    [string] $ConfigDir,
    [string] $ConfigFile,
    [string] $WorkingDir,
    [int] $ManagementPort = 0,
    [switch] $ManagementPasswordFile,
    [string] $ExtraOptions = '',
    [switch] $ReleaseHold,
    [int] $ObserveSeconds = 10
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$PipeName = 'openvpn\service'
$TestConfigName = 'risk1-test.ovpn'
$SubdirName = 'openvpn_flutter_windows_risk1'

function Write-Section([string] $title) {
    Write-Host ''
    Write-Host "=== $title ===" -ForegroundColor Cyan
}

# --------------------------------------------------------------------------
# Machine and user
# --------------------------------------------------------------------------

function Get-OpenVpnSettings {
    $key = 'HKLM:\SOFTWARE\OpenVPN'
    if (-not (Test-Path $key)) { return $null }
    $item = Get-Item $key
    $settings = [ordered]@{ install_dir = $item.GetValue('') }
    foreach ($name in 'exe_path', 'config_dir', 'autostart_config_dir', 'log_dir', 'ovpn_admin_group', 'ovpn_service_user') {
        $settings[$name] = $item.GetValue($name)
    }
    # Same defaults as openvpnserv (common.c, GetOpenvpnSettings).
    if (-not $settings.config_dir) { $settings.config_dir = Join-Path $settings.install_dir 'config\' }
    if (-not $settings.config_dir.EndsWith('\')) { $settings.config_dir += '\' }
    if (-not $settings.exe_path) { $settings.exe_path = Join-Path $settings.install_dir 'bin\openvpn.exe' }
    if (-not $settings.ovpn_admin_group) { $settings.ovpn_admin_group = 'OpenVPN Administrators' }
    return $settings
}

function Show-Environment($settings) {
    Write-Section 'Environment'
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    Write-Host "User            : $($identity.Name)"
    Write-Host "Elevated        : $($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator))"
    # Positional headers: whoami's column names are localized.
    $groups = whoami /groups /fo csv /nh | ConvertFrom-Csv -Header Name, Type, Sid, Attributes |
        Where-Object { $_.Sid -eq 'S-1-5-32-544' -or $_.Name -match 'OpenVPN' } |
        ForEach-Object { "$($_.Name) [$($_.Attributes)]" }
    Write-Host "Relevant groups : $(if ($groups) { $groups -join '; ' } else { '(none)' })"
    if ($null -eq $settings) {
        Write-Host 'HKLM\SOFTWARE\OpenVPN not found: OpenVPN is not installed.' -ForegroundColor Red
        return
    }
    foreach ($entry in $settings.GetEnumerator()) {
        Write-Host ('{0,-16}: {1}' -f $entry.Key, $entry.Value)
    }
    if (Test-Path $settings.exe_path) {
        Write-Host "openvpn.exe     : $((Get-Item $settings.exe_path).VersionInfo.ProductVersion)"
    }
    $group = $settings.ovpn_admin_group
    $localGroup = $null
    try { $localGroup = Get-LocalGroup -Name $group -ErrorAction Stop } catch { }
    if ($localGroup) {
        $members = @(Get-LocalGroupMember -Group $group -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
        Write-Host "Group '$group': exists, members: $($members -join ', ')"
    } else {
        Write-Host "Group '$group': does not exist (the MSI does not create it)"
    }
    $service = Get-Service -Name OpenVPNServiceInteractive -ErrorAction SilentlyContinue
    if ($service) {
        Write-Host "Service         : $($service.Status), start type $($service.StartType)"
    } else {
        Write-Host 'Service         : OpenVPNServiceInteractive not found' -ForegroundColor Red
    }
    Write-Host "ACL of config_dir:"
    # No trailing '\': it would escape the closing quote of the native argument.
    try {
        icacls $settings.config_dir.TrimEnd('\') 2>&1 | Select-Object -First 8 | ForEach-Object { Write-Host "  $_" }
    } catch {
        Write-Host "  icacls failed: $($_.Exception.Message)"
    }
}

# --------------------------------------------------------------------------
# Test configuration
# --------------------------------------------------------------------------

function Get-TestConfig {
    # Passes OpenVPN's option checks without real keys: auth-user-pass is the
    # client authentication, peer-fingerprint replaces the CA. Nothing is
    # contacted before the management hold is released, and 192.0.2.1
    # (TEST-NET-1) never answers anyway.
    $fingerprint = (@('00') * 32) -join ':'
    return @"
# openvpn_flutter_windows risk 1 probe; safe to delete.
client
dev tun
proto udp
remote 192.0.2.1 1194
nobind
auth-user-pass
auth-nocache
peer-fingerprint $fingerprint
connect-retry-max 1
verb 4
"@
}

function Write-TestConfig([string] $folder) {
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    $path = Join-Path $folder $TestConfigName
    # OpenVPN reads the file as the user; ASCII keeps it simple.
    [IO.File]::WriteAllText($path, (Get-TestConfig), [Text.Encoding]::ASCII)
    return $path
}

# --------------------------------------------------------------------------
# Interactive Service pipe
# --------------------------------------------------------------------------

function Open-ServicePipe {
    # Asynchronous, so that a pending read never blocks Dispose().
    $pipe = New-Object IO.Pipes.NamedPipeClientStream('.', $PipeName, [IO.Pipes.PipeDirection]::InOut,
        [IO.Pipes.PipeOptions]::Asynchronous)
    $pipe.Connect(3000)
    try {
        # The service pipe is in message mode, like the Rust client does.
        $pipe.ReadMode = [IO.Pipes.PipeTransmissionMode]::Message
    } catch {
        Write-Host "  (message read mode not set: $($_.Exception.Message))"
    }
    return $pipe
}

function Send-StartupData($pipe, [string] $workdir, [string] $options, [string] $stdin) {
    # Three UTF-16LE strings, each NUL-terminated (interactive.c, GetStartupData).
    $data = [Text.Encoding]::Unicode.GetBytes($workdir + "`0" + $options + "`0" + $stdin + "`0")
    if ($data.Length / 2 -gt 4096) {
        Write-Host "  Warning: $($data.Length / 2) WCHARs; the service rejects more than 4096." -ForegroundColor Yellow
    }
    $pipe.Write($data, 0, $data.Length)
    $pipe.Flush()
}

# Returns the next message as text, or $null after $timeoutMs.
function Read-ServiceMessage($pipe, [int] $timeoutMs) {
    if (-not $script:pendingRead) {
        $script:readBuffer = New-Object byte[] 8192
        $script:pendingRead = $pipe.ReadAsync($script:readBuffer, 0, $script:readBuffer.Length)
    }
    if (-not $script:pendingRead.Wait($timeoutMs)) { return $null }
    $task = $script:pendingRead
    $script:pendingRead = $null
    if ($task.IsFaulted) { throw $task.Exception.InnerException }
    $count = $task.Result
    if ($count -eq 0) { return '' }
    return [Text.Encoding]::Unicode.GetString($script:readBuffer, 0, $count)
}

function Show-ServiceMessage([string] $text) {
    # Three lines (interactive.c, ReturnProcessId / ReturnError):
    #   success: 0x00000000 / 0x<pid> / "Process ID"
    #   error  : 0x<code>   / <context or validation message> / <system message>
    $lines = $text -split "`n"
    Write-Host '  Raw answer:'
    foreach ($line in $lines) { Write-Host "    | $($line.TrimEnd())" }
    $code = [Convert]::ToUInt32($lines[0].Trim().Replace('0x', ''), 16)
    $result = [ordered]@{ code = $code; pid = $null; message = '' }
    if ($code -eq 0 -and $lines.Count -ge 2) {
        $result.pid = [Convert]::ToUInt32($lines[1].Trim().Replace('0x', ''), 16)
    } else {
        $result.message = (($lines | Select-Object -Skip 1) -join ' ').Trim()
    }
    $names = @{
        '0x20000000' = 'ERROR_OPENVPN_STARTUP (openvpn.exe exited with an error)'
        '0x20000001' = 'ERROR_STARTUP_DATA (rejected startup data, e.g. option or config location)'
        '0x20000002' = 'ERROR_MESSAGE_DATA'
        '0x20000003' = 'ERROR_MESSAGE_TYPE'
    }
    $hex = '0x{0:x8}' -f $code
    if ($code -eq 0) {
        Write-Host "  => ACCEPTED, openvpn.exe PID $($result.pid)" -ForegroundColor Green
    } elseif ($names.ContainsKey($hex)) {
        Write-Host "  => REJECTED $hex $($names[$hex])" -ForegroundColor Red
    } else {
        Write-Host ("  => ERROR 0x{0:x8} (Win32 error {0})" -f $code) -ForegroundColor Red
    }
    return $result
}

# --------------------------------------------------------------------------
# Management interface
# --------------------------------------------------------------------------

function Connect-Management([int] $port, [string] $password, [int] $timeoutMs = 5000) {
    $deadline = [DateTime]::UtcNow.AddMilliseconds($timeoutMs)
    while ([DateTime]::UtcNow -lt $deadline) {
        $client = $null
        try {
            $client = New-Object Net.Sockets.TcpClient
            $client.Connect('127.0.0.1', $port)
            $stream = $client.GetStream()
            $stream.ReadTimeout = 1000
            $session = [pscustomobject]@{
                Client = $client
                Reader = New-Object IO.StreamReader($stream, [Text.Encoding]::UTF8)
                Writer = New-Object IO.StreamWriter($stream, [Text.Encoding]::ASCII)
            }
            $session.Writer.NewLine = "`n"
            $session.Writer.AutoFlush = $true
            if ($password) {
                # The prompt has no newline: read it as characters.
                $prompt = ''
                while ($prompt -notmatch 'ENTER PASSWORD:') {
                    $c = $session.Reader.Read()
                    if ($c -lt 0) { throw 'management interface closed' }
                    $prompt += [char]$c
                }
                Write-Host "  < $prompt"
                $session.Writer.WriteLine($password)
            }
            return $session
        } catch {
            if ($client) { $client.Close() }
            Start-Sleep -Milliseconds 250
        }
    }
    return $null
}

function Read-ManagementLines($session, [int] $seconds, [scriptblock] $onLine) {
    $deadline = [DateTime]::UtcNow.AddSeconds($seconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        try {
            $line = $session.Reader.ReadLine()
        } catch [IO.IOException] {
            continue
        }
        if ($null -eq $line) { return }
        Write-Host "  < $line"
        if ($onLine) {
            $stop = & $onLine $line
            if ($stop) { return }
        }
    }
}

function Send-ManagementCommand($session, [string] $command, [int] $seconds = 3) {
    Write-Host "  > $command"
    $session.Writer.WriteLine($command)
    Read-ManagementLines $session $seconds { param($line) $line -eq 'END' -or $line -match '^(SUCCESS|ERROR):' }
}

# --------------------------------------------------------------------------
# Main
# --------------------------------------------------------------------------

$settings = Get-OpenVpnSettings
Show-Environment $settings
if ($null -eq $settings) { exit 2 }

Write-Section "Case $Case"
$stdin = ''
$configPath = $null
switch ($Case) {
    'AppDir' { if (-not $ConfigDir) { $ConfigDir = Join-Path $env:LOCALAPPDATA 'OpenVpnFlutterWindowsRisk1' } }
    'UserConfig' { if (-not $ConfigDir) { $ConfigDir = Join-Path $env:USERPROFILE 'OpenVPN\config' } }
    'GlobalDir' { if (-not $ConfigDir) { $ConfigDir = $settings.config_dir.TrimEnd('\') } }
    'GlobalSubdir' { if (-not $ConfigDir) { $ConfigDir = Join-Path $settings.config_dir $SubdirName } }
    'Custom' { if (-not $ConfigDir -and -not $ConfigFile) { throw 'Custom needs -ConfigDir or -ConfigFile.' } }
}

if ($Case -eq 'Stdin') {
    $stdin = Get-TestConfig
    if (-not $WorkingDir) { $WorkingDir = $env:TEMP }
} elseif ($Case -eq 'DeniedOption') {
    if (-not $WorkingDir) { $WorkingDir = $env:TEMP }
} elseif ($ConfigFile) {
    $configPath = (Resolve-Path $ConfigFile).Path
} else {
    try {
        $configPath = Write-TestConfig $ConfigDir
        Write-Host "Test config written: $configPath"
    } catch {
        $existing = Join-Path $ConfigDir $TestConfigName
        if (Test-Path $existing) {
            $configPath = $existing
            Write-Host "Cannot write in $ConfigDir; using the existing $configPath"
        } else {
            Write-Host "Cannot write in ${ConfigDir}: $($_.Exception.Message)" -ForegroundColor Yellow
            $template = Join-Path $env:TEMP $TestConfigName
            [IO.File]::WriteAllText($template, (Get-TestConfig), [Text.Encoding]::ASCII)
            Write-Host 'This is expected for config_dir. As an administrator, run:'
            if ($Case -eq 'GlobalSubdir') {
                Write-Host "  New-Item -ItemType Directory -Force '$ConfigDir'"
                Write-Host "  icacls '$ConfigDir' /grant '*S-1-5-32-545:(OI)(CI)M'   # Users: modify (what an installer would do)"
            }
            Write-Host "  Copy-Item '$template' '$ConfigDir\'"
            Write-Host 'then run this script again as the standard user.'
            exit 3
        }
    }
}
if (-not $WorkingDir) { $WorkingDir = Split-Path $configPath -Parent }

if ($ManagementPort -eq 0) { $ManagementPort = Get-Random -Minimum 49152 -Maximum 65000 }
$logFile = Join-Path $env:TEMP 'risk1-openvpn.log'
Remove-Item $logFile -ErrorAction SilentlyContinue

$management = "--management 127.0.0.1 $ManagementPort"
$managementPassword = $null
if ($ManagementPasswordFile) {
    $managementPassword = [Guid]::NewGuid().ToString('N')
    $passwordFile = Join-Path $env:TEMP 'risk1-management.pw'
    [IO.File]::WriteAllText($passwordFile, $managementPassword + "`n", [Text.Encoding]::ASCII)
    $management += " `"$passwordFile`""
}

$options = switch ($Case) {
    'Stdin' { "--config stdin $management --management-hold --management-query-passwords" }
    'DeniedOption' { "$management --dev tun" }
    default { "--config `"$configPath`" $management --management-hold --management-query-passwords" }
}
$options += " --log `"$logFile`" --verb 4"
if ($ExtraOptions) { $options += " $ExtraOptions" }

Write-Host "Working dir : $WorkingDir"
Write-Host "Options     : $options"
if ($stdin) { Write-Host "Stdin       : test configuration ($($stdin.Length) characters)" }

Write-Section 'Service answer'
$script:pendingRead = $null
$pipe = $null
try {
    $pipe = Open-ServicePipe
} catch {
    Write-Host "Cannot open \\.\pipe\$PipeName : $($_.Exception.Message)" -ForegroundColor Red
    Write-Host 'Is OpenVPNServiceInteractive running?'
    exit 4
}

$openvpnPid = $null
try {
    Send-StartupData $pipe $WorkingDir $options $stdin
    $answer = Read-ServiceMessage $pipe 10000
    if ($null -eq $answer) {
        Write-Host 'No answer within 10 s.' -ForegroundColor Red
        exit 5
    }
    $result = Show-ServiceMessage $answer
    $openvpnPid = $result.pid

    if ($openvpnPid) {
        Write-Section 'Management interface'
        $session = Connect-Management $ManagementPort $managementPassword
        if ($null -eq $session) {
            Write-Host "Nothing listens on 127.0.0.1:$ManagementPort." -ForegroundColor Red
        } else {
            Read-ManagementLines $session 2 { param($line) $line -match '^>HOLD:' }
            Send-ManagementCommand $session 'version'
            Send-ManagementCommand $session 'state'
            if ($ReleaseHold) {
                Send-ManagementCommand $session 'state on'
                Send-ManagementCommand $session 'hold release'
                Read-ManagementLines $session $ObserveSeconds {
                    param($line)
                    if ($line -match "^>PASSWORD:Need 'Auth'") {
                        Write-Host '  > username/password "Auth" (dummy)'
                        $session.Writer.WriteLine('username "Auth" risk1')
                        $session.Writer.WriteLine('password "Auth" risk1')
                    }
                    return $false
                }
            }
        }

        Write-Section 'Further service messages'
        try {
            $more = Read-ServiceMessage $pipe ([Math]::Min($ObserveSeconds, 3) * 1000)
            if ($more) { Show-ServiceMessage $more | Out-Null } else { Write-Host '  (none)' }
        } catch {
            Write-Host "  pipe read failed: $($_.Exception.Message)"
        }

        Write-Section 'Closing the service pipe'
        $pipe.Dispose()
        $pipe = $null
        Start-Sleep -Seconds 3
        if (Get-Process -Id $openvpnPid -ErrorAction SilentlyContinue) {
            Write-Host "  openvpn.exe ($openvpnPid) still runs: closing the pipe does NOT stop it." -ForegroundColor Yellow
        } else {
            Write-Host "  openvpn.exe ($openvpnPid) is gone: closing the pipe stops it." -ForegroundColor Yellow
        }

        if ($session -and (Get-Process -Id $openvpnPid -ErrorAction SilentlyContinue)) {
            Write-Section 'Stop'
            try {
                Send-ManagementCommand $session 'signal SIGTERM'
            } catch {
                Write-Host "  $($_.Exception.Message)"
            }
            $session.Client.Close()
        }
        Start-Sleep -Seconds 2
        if (Get-Process -Id $openvpnPid -ErrorAction SilentlyContinue) {
            # The service grants the user PROCESS_TERMINATE (interactive.c, ea[1]).
            Stop-Process -Id $openvpnPid -Force
            Write-Host "  openvpn.exe ($openvpnPid) terminated."
        }
    }
} finally {
    if ($pipe) { $pipe.Dispose() }
    if ($ManagementPasswordFile) { Remove-Item $passwordFile -ErrorAction SilentlyContinue }
}

if (Test-Path $logFile) {
    Write-Section "openvpn.exe log ($logFile, last 30 lines)"
    Get-Content $logFile -Tail 30 | ForEach-Object { Write-Host "  $_" }
}
