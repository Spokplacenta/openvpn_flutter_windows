# CI only: checks what a build with OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME=ON
# put next to the app, independently of the CMake checks: the four files of
# the target architecture only, signed by OpenVPN Inc., OpenVPN's license,
# and an openvpn.exe 2.7.8 that loads its DLLs and runs (`--version`).
param(
  [Parameter(Mandatory)] [ValidateSet('x64', 'arm64')] [string] $Arch,
  [Parameter(Mandatory)] [string] $BundleDir
)
$ErrorActionPreference = 'Stop'

$machines = @{ x64 = 0x8664; arm64 = 0xAA64 }
$other = @{ x64 = 'arm64'; arm64 = 'x64' }[$Arch]
$files = @('openvpn.exe', "libcrypto-3-$Arch.dll", "libssl-3-$Arch.dll", 'libpkcs11-helper-1.dll')

foreach ($name in $files) {
  $path = Join-Path $BundleDir $name
  if (-not (Test-Path -LiteralPath $path)) { throw "$name is missing in $BundleDir" }
  $bytes = [IO.File]::ReadAllBytes($path)
  $pe = [BitConverter]::ToInt32($bytes, 0x3C)
  $machine = [BitConverter]::ToUInt16($bytes, $pe + 4)
  if ($machine -ne $machines[$Arch]) {
    throw ("{0}: PE machine 0x{1:X4}, expected 0x{2:X4}" -f $name, $machine, $machines[$Arch])
  }
  $signature = Get-AuthenticodeSignature -LiteralPath $path
  $subject = $signature.SignerCertificate.Subject
  if ($signature.Status -ne 'Valid' -or $subject -notmatch '(^|, )O=OpenVPN Inc\.(,|$)') {
    throw "${name}: signature $($signature.Status), signer '$subject'"
  }
  "{0}: machine 0x{1:X4}, signed by OpenVPN Inc. ({2}), SHA-256 {3}" -f $name, $machine,
    $signature.SignerCertificate.Thumbprint, (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash
}

# Nothing of the other architecture, and no other OpenVPN file.
foreach ($name in @("libcrypto-3-$other.dll", "libssl-3-$other.dll", 'openvpnserv.exe', 'tapctl.exe', 'openvpn-gui.exe')) {
  if (Test-Path -LiteralPath (Join-Path $BundleDir $name)) { throw "$name must not be bundled" }
}

# OpenVPN's license goes with the binaries.
$license = Join-Path $BundleDir 'openvpn-license.txt'
if (-not (Test-Path -LiteralPath $license) -or
    -not (Select-String -LiteralPath $license -Pattern 'GPL license version 2' -Quiet)) {
  throw 'openvpn-license.txt is missing or is not OpenVPN''s license'
}

$version = (Get-Item -LiteralPath (Join-Path $BundleDir 'openvpn.exe')).VersionInfo.ProductVersion
if ($version -notmatch '^2\.7\.8(\.0)?$') { throw "openvpn.exe version $version, expected 2.7.8" }

# Runs it: the DLLs load for this architecture. `--version` needs no driver
# and no rights; its exit code is not meaningful.
$ErrorActionPreference = 'Continue'
$output = & (Join-Path $BundleDir 'openvpn.exe') --version 2>&1 | Out-String
$ErrorActionPreference = 'Stop'
$output
if ($output -notmatch 'OpenVPN 2\.7\.8 ') { throw 'openvpn.exe --version did not run' }
"Bundled OpenVPN runtime for $Arch verified"
