# CI only: runs the bundled runtime's CMake part (windows/test/bundled_runtime)
# with each input it accepts, and with altered files it must refuse.
param(
  [Parameter(Mandatory)] [ValidateSet('x64', 'arm64')] [string] $Arch,
  # The app folder of a build with the bundled runtime.
  [Parameter(Mandatory)] [string] $BundleDir,
  # The MSI that build downloaded.
  [Parameter(Mandatory)] [string] $Msi,
  [Parameter(Mandatory)] [string] $WorkDir
)
$ErrorActionPreference = 'Stop'

$BundleDir = (Resolve-Path -LiteralPath $BundleDir).Path
$Msi = (Resolve-Path -LiteralPath $Msi).Path
$source = Join-Path $PSScriptRoot '..\..\windows\test\bundled_runtime'
$other = @{ x64 = 'arm64'; arm64 = 'x64' }[$Arch]
$files = @('openvpn.exe', "libcrypto-3-$Arch.dll", "libssl-3-$Arch.dll", 'libpkcs11-helper-1.dll')
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null

function Invoke-Check([string] $Name, [string[]] $Arguments) {
  $build = Join-Path $WorkDir $Name
  # CMake's messages go to stderr: not an error here.
  $ErrorActionPreference = 'Continue'
  $output = & cmake -S $source -B $build @Arguments 2>&1 | Out-String
  return @{ Code = $LASTEXITCODE; Output = $output }
}

function Expect-Accepted([string] $Name, [string[]] $Arguments) {
  $result = Invoke-Check $Name $Arguments
  if ($result.Code -ne 0) { $result.Output; throw "${Name}: refused, expected accepted" }
  "${Name}: accepted"
}

function Expect-Refused([string] $Name, [string] $Reason, [string[]] $Arguments) {
  $result = Invoke-Check $Name $Arguments
  if ($result.Code -eq 0) { $result.Output; throw "${Name}: accepted, expected refused" }
  if ($result.Output -notmatch $Reason) { $result.Output; throw "${Name}: refused, but not for '$Reason'" }
  "${Name}: refused ($Reason)"
}

function Copy-Runtime([string] $From, [string] $To) {
  New-Item -ItemType Directory -Force -Path $To | Out-Null
  foreach ($name in $files) { Copy-Item -LiteralPath (Join-Path $From $name) -Destination $To }
}

# Flips one byte in the middle of a file.
function Edit-Byte([string] $Path) {
  $bytes = [IO.File]::ReadAllBytes($Path)
  $bytes[[int]($bytes.Length / 2)] = $bytes[[int]($bytes.Length / 2)] -bxor 0xFF
  [IO.File]::WriteAllBytes($Path, $bytes)
}

$target = "-DFLUTTER_TARGET_PLATFORM=windows-$Arch"

# Accepted inputs: a local MSI (offline), a local folder (offline), and the
# download of the other architecture's MSI (its own pinned SHA-256).
Expect-Accepted 'local-msi' @($target, "-DOPENVPN_FLUTTER_WINDOWS_RUNTIME_MSI=$Msi")
Expect-Accepted 'local-dir' @($target, "-DOPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR=$BundleDir")
Expect-Accepted 'download-other-arch' @("-DFLUTTER_TARGET_PLATFORM=windows-$other")

# An MSI with one byte changed: the pinned SHA-256 refuses it.
$tamperedMsi = Join-Path $WorkDir 'tampered.msi'
Copy-Item -LiteralPath $Msi -Destination $tamperedMsi
Edit-Byte $tamperedMsi
Expect-Refused 'tampered-msi' 'SHA-256' @($target, "-DOPENVPN_FLUTTER_WINDOWS_RUNTIME_MSI=$tamperedMsi")

# A folder whose openvpn.exe has one byte changed: the signature refuses it.
$tamperedDir = Join-Path $WorkDir 'tampered-dir'
Copy-Runtime $BundleDir $tamperedDir
Edit-Byte (Join-Path $tamperedDir 'openvpn.exe')
Expect-Refused 'tampered-exe' 'Authenticode' @($target, "-DOPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR=$tamperedDir")

# A folder with the other architecture's openvpn.exe (validly signed): the
# PE machine refuses it.
$otherExe = Get-ChildItem -Recurse -File -Filter 'openvpn.exe' -Path (Join-Path $WorkDir 'download-other-arch') |
  Where-Object { $_.Directory.Name -eq 'bin' } | Select-Object -First 1
if (-not $otherExe) { throw "no $other openvpn.exe was extracted" }
$wrongArchDir = Join-Path $WorkDir 'wrong-arch-dir'
Copy-Runtime $BundleDir $wrongArchDir
Copy-Item -LiteralPath $otherExe.FullName -Destination (Join-Path $wrongArchDir 'openvpn.exe') -Force
Expect-Refused 'wrong-arch-exe' 'PE machine' @($target, "-DOPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR=$wrongArchDir")

'Every input was accepted or refused as expected'
# The last refused check left a non-zero $LASTEXITCODE: not this script's.
exit 0
