# Build-time helper of the opt-in bundled runtime (openvpn_runtime.cmake).
# Never run by the app.
#
#   -Extract: administrative install of the official OpenVPN MSI
#     (`msiexec /a`), which only unpacks its files in -Destination: no
#     service, no driver, nothing registered.
#   -Verify: checks every -Files entry (and the MSI, when given): a valid
#     Authenticode signature by "OpenVPN Inc.", the PE machine of -Arch, and
#     openvpn.exe's product version.
#
# Windows PowerShell 5.1 or later. Lists are '|'-separated, so that CMake
# passes them as one argument.
param(
  [switch] $Extract,
  [switch] $Verify,
  [string] $Msi,
  [string] $Destination,
  [ValidateSet('x64', 'arm64')] [string] $Arch,
  [string] $Version,
  [string] $Files
)

$ErrorActionPreference = 'Stop'

function Assert-OpenvpnSignature([string] $Path) {
  $signature = Get-AuthenticodeSignature -LiteralPath $Path
  if ($signature.Status -ne 'Valid') {
    throw "${Path}: the Authenticode signature is $($signature.Status): $($signature.StatusMessage)"
  }
  $subject = $signature.SignerCertificate.Subject
  if ($subject -notmatch '(^|, )O=OpenVPN Inc\.(,|$)' -or
      $subject -notmatch '(^|, )CN=OpenVPN Inc\.(,|$)') {
    throw "${Path}: signed by '$subject', not by OpenVPN Inc."
  }
  Write-Host "${Path}: signed by OpenVPN Inc. ($($signature.SignerCertificate.Thumbprint))"
}

function Get-PeMachine([string] $Path) {
  $stream = [IO.File]::OpenRead($Path)
  try {
    $header = New-Object byte[] 4096
    $read = $stream.Read($header, 0, $header.Length)
  } finally {
    $stream.Dispose()
  }
  if ($read -lt 0x40 -or $header[0] -ne 0x4D -or $header[1] -ne 0x5A) {
    throw "${Path}: not a PE file"
  }
  $pe = [BitConverter]::ToInt32($header, 0x3C)
  if ($pe -lt 0 -or $pe + 6 -gt $read -or
      [BitConverter]::ToUInt32($header, $pe) -ne 0x00004550) {
    throw "${Path}: no PE header"
  }
  return [BitConverter]::ToUInt16($header, $pe + 4)
}

if ($Extract) {
  if (-not $Msi -or -not $Destination) { throw '-Extract needs -Msi and -Destination' }
  $log = "$Destination.log"
  $arguments = @('/a', "`"$Msi`"", '/qn', "TARGETDIR=`"$Destination`"", '/L*v', "`"$log`"")
  $process = Start-Process -FilePath "$env:SystemRoot\System32\msiexec.exe" `
    -ArgumentList $arguments -Wait -PassThru -NoNewWindow
  if ($process.ExitCode -ne 0) {
    throw "msiexec /a failed with exit code $($process.ExitCode); see $log"
  }
  Write-Host "Extracted $Msi in $Destination"
}

if ($Verify) {
  if (-not $Arch -or -not $Version -or -not $Files) { throw '-Verify needs -Arch, -Version and -Files' }
  $expected = @{ x64 = 0x8664; arm64 = 0xAA64 }[$Arch]
  if ($Msi) {
    Assert-OpenvpnSignature $Msi
  }
  foreach ($file in $Files.Split('|')) {
    Assert-OpenvpnSignature $file
    $machine = Get-PeMachine $file
    if ($machine -ne $expected) {
      throw ("{0}: PE machine 0x{1:X4}, expected 0x{2:X4} ({3})" -f $file, $machine, $expected, $Arch)
    }
    if ([IO.Path]::GetFileName($file) -ieq 'openvpn.exe') {
      $product = (Get-Item -LiteralPath $file).VersionInfo.ProductVersion
      if ($product -notmatch ('^' + [regex]::Escape($Version) + '(\.0)?$')) {
        throw "${file}: version $product, expected $Version"
      }
    }
  }
  Write-Host "OpenVPN $Version runtime for $Arch verified"
}
