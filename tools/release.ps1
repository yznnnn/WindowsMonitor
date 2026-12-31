#requires -Version 5.1
<#
.SYNOPSIS
Build, verify, and stage a local WindowsMonitor release artifact.

.DESCRIPTION
The repository-root VERSION file is the source of truth. By default this script
requires a clean working tree and a v<VERSION> tag at HEAD. For iterating on the
release pipeline locally, -AllowDirty skips those two release-only checks and
records dirty=true in the provenance file.

The build toolchain is w64devkit (cmake, ninja, g++ and objdump) on PATH.

The main executable embeds a requireAdministrator manifest. The smoke test
launches it with the RunAsInvoker compatibility layer only to exercise the
non-privileged --version, --prepare-temperature and --prepare-vnt entry points
without a UAC prompt; the embedded manifest itself is checked separately.
#>
[CmdletBinding()]
param(
    [string]$BuildDir,
    [string]$DistDir,
    [switch]$AllowDirty,
    [switch]$SkipTests
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$version = (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $BuildDir = Join-Path $root 'out\release'
}
if ([string]::IsNullOrWhiteSpace($DistDir)) {
    $DistDir = Join-Path (Join-Path $root 'release') $version
}
Set-Location -LiteralPath $root
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$DistDir = [IO.Path]::GetFullPath($DistDir)

$versionMatch = [regex]::Match($version, '^(?<major>[0-9]+)\.(?<minor>[0-9]+)\.(?<patch>[0-9]+)(?:-[0-9A-Za-z.-]+)?$')
if (-not $versionMatch.Success) {
    throw "VERSION must contain a semantic version such as 0.2.0 or 0.2.0-rc.1; got '$version'"
}
$expectedFileVersion = "$($versionMatch.Groups['major'].Value).$($versionMatch.Groups['minor'].Value).$($versionMatch.Groups['patch'].Value).0"

foreach ($toolName in @('cmake', 'ninja', 'ctest', 'objdump', 'g++', 'git')) {
    if (-not (Get-Command $toolName -ErrorAction SilentlyContinue)) {
        throw "$toolName was not found in PATH. Prepend the w64devkit bin directory to PATH, for example: `$env:Path = 'C:\path\to\w64devkit\bin;' + `$env:Path"
    }
}

$tag = "v$version"
$headTags = @(& git tag --points-at HEAD)
$dirtyBefore = @(& git status --porcelain)
if ($LASTEXITCODE -ne 0) {
    throw 'git status failed; is this a Git working tree?'
}
if (-not $AllowDirty) {
    if ($dirtyBefore.Count -gt 0) {
        throw "The working tree is not clean. Commit all changes and tag the commit $tag, or use -AllowDirty for a local verification build."
    }
    if ($headTags -notcontains $tag) {
        throw "HEAD is not tagged $tag. Tag the release commit first (for example: git tag -a $tag -m 'WindowsMonitor $version'), or use -AllowDirty for a local verification build."
    }
} else {
    Write-Warning "-AllowDirty: skipping the clean-tree and $tag tag checks; this is a local verification build, not a formal release."
}

Write-Host "Configuring WindowsMonitor $version ..."
& cmake -S $root -B $BuildDir -G Ninja -DCMAKE_BUILD_TYPE=Release -DWM_REQUIRE_SENSORHOST=ON
if ($LASTEXITCODE -ne 0) {
    throw "CMake configure failed with exit code $LASTEXITCODE."
}

Write-Host 'Building Release ...'
& cmake --build $BuildDir --parallel
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE."
}

if (-not $SkipTests) {
    Write-Host 'Running tests ...'
    & ctest --test-dir $BuildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) {
        throw "Tests failed with exit code $LASTEXITCODE."
    }
}

$exePath = Join-Path $BuildDir 'bin\WindowsMonitor.exe'
if (-not (Test-Path -LiteralPath $exePath -PathType Leaf)) {
    throw "The build did not produce $exePath"
}

$versionInfo = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($exePath)
if ($versionInfo.FileVersion -ne $expectedFileVersion) {
    throw "FileVersion mismatch: expected $expectedFileVersion, got $($versionInfo.FileVersion)"
}
if ($versionInfo.ProductVersion -ne $version) {
    throw "ProductVersion mismatch: expected $version, got $($versionInfo.ProductVersion)"
}
if ($versionInfo.OriginalFilename -ne 'WindowsMonitor.exe') {
    throw "Unexpected OriginalFilename in version resource: $($versionInfo.OriginalFilename)"
}
Write-Host "Version resource verified: FileVersion $expectedFileVersion, ProductVersion $version"

# Extract RT_MANIFEST (resource type 24, ID 1) from the PE resource table and
# verify requestedExecutionLevel via XML parsing, rather than scanning raw exe
# bytes which could match unrelated data strings.
if (-not ('WindowsMonitorRelease.ManifestResourceReader' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

namespace WindowsMonitorRelease
{
    public static class ManifestResourceReader
    {
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr LoadLibraryExW(string lpFileName, IntPtr hFile, uint dwFlags);

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr FindResourceW(IntPtr hModule, IntPtr lpName, IntPtr lpType);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern uint SizeofResource(IntPtr hModule, IntPtr hResInfo);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr LoadResource(IntPtr hModule, IntPtr hResInfo);

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr LockResource(IntPtr hResData);

        [DllImport("kernel32.dll")]
        private static extern bool FreeLibrary(IntPtr hModule);

        public static string ReadManifest(string path)
        {
            const uint LoadLibraryAsDatafile = 0x00000002;
            IntPtr module = LoadLibraryExW(path, IntPtr.Zero, LoadLibraryAsDatafile);
            if (module == IntPtr.Zero)
            {
                throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(), "LoadLibraryExW failed");
            }
            try
            {
                IntPtr resource = FindResourceW(module, new IntPtr(1), new IntPtr(24));
                if (resource == IntPtr.Zero)
                {
                    throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(), "RT_MANIFEST not found");
                }
                uint size = SizeofResource(module, resource);
                IntPtr data = LoadResource(module, resource);
                IntPtr pointer = data != IntPtr.Zero ? LockResource(data) : IntPtr.Zero;
                if (pointer == IntPtr.Zero || size == 0)
                {
                    throw new InvalidOperationException("RT_MANIFEST resource is empty.");
                }
                byte[] bytes = new byte[size];
                Marshal.Copy(pointer, bytes, 0, (int)size);
                return System.Text.Encoding.UTF8.GetString(bytes).TrimEnd('\0');
            }
            finally
            {
                FreeLibrary(module);
            }
        }
    }
}
'@
}
$manifestText = [WindowsMonitorRelease.ManifestResourceReader]::ReadManifest($exePath)
try {
    $manifestXml = [xml]$manifestText
} catch {
    throw "RT_MANIFEST is not valid XML: $($_.Exception.Message)"
}
$execLevelNode = $manifestXml.SelectSingleNode("//*[local-name()='requestedExecutionLevel']")
$execLevel = if ($null -ne $execLevelNode) { $execLevelNode.GetAttribute('level') } else { '' }
if ($execLevel -ne 'requireAdministrator') {
    throw "The WindowsMonitor.exe RT_MANIFEST requests '$execLevel', expected 'requireAdministrator'."
}
Write-Host 'Manifest check passed: RT_MANIFEST (type 24, ID 1) requests requireAdministrator.'

$objdumpOutput = & objdump -p $exePath
if ($LASTEXITCODE -ne 0) {
    throw 'objdump failed while inspecting the executable imports.'
}
$imports = @(
    foreach ($line in $objdumpOutput) {
        if ("$line" -match 'DLL Name:\s*(\S+)') {
            $Matches[1]
        }
    }
)
$imports = @($imports | Sort-Object -Unique)
if ($imports.Count -eq 0) {
    throw 'No DLL imports were found; the import check cannot confirm that the artifact is self-contained.'
}
$dllCharsMatch = [regex]::Match(($objdumpOutput -join "`n"), 'DllCharacteristics\s+([0-9A-Fa-f]+)')
if (-not $dllCharsMatch.Success) {
    throw 'objdump did not report PE DllCharacteristics; cannot verify ASLR/DEP flags.'
}
$dllCharacteristics = [Convert]::ToUInt32($dllCharsMatch.Groups[1].Value, 16)
if (($dllCharacteristics -band 0x0040) -eq 0 -or ($dllCharacteristics -band 0x0100) -eq 0) {
    throw "PE DllCharacteristics 0x$($dllCharacteristics.ToString('X')) is missing DYNAMIC_BASE (0x40) or NX_COMPAT (0x100)."
}
$system32 = Join-Path $env:SystemRoot 'System32'
foreach ($dll in $imports) {
    if (-not (Test-Path -LiteralPath (Join-Path $system32 $dll) -PathType Leaf)) {
        throw "Non-system dependency found: $dll. The release must only import Windows system DLLs."
    }
}
Write-Host "Import check passed: $($imports.Count) Windows system DLLs, no bundled runtime dependencies."

function Invoke-WindowsMonitorCli {
    param(
        [Parameter(Mandatory = $true)][string]$Executable,
        [Parameter(Mandatory = $true)][string]$Argument,
        [Parameter(Mandatory = $true)][string]$OutputPath
    )
    $errorPath = $OutputPath + '.stderr'
    $process = Start-Process -FilePath $Executable -ArgumentList $Argument -Wait -PassThru -WindowStyle Hidden -RedirectStandardOutput $OutputPath -RedirectStandardError $errorPath
    if ($process.ExitCode -ne 0) {
        $errorText = ''
        if (Test-Path -LiteralPath $errorPath) {
            $errorText = Get-Content -LiteralPath $errorPath -Raw
        }
        $stdOutText = ''
        if (Test-Path -LiteralPath $OutputPath) {
            $stdOutText = Get-Content -LiteralPath $OutputPath -Raw
        }
        throw "WindowsMonitor $Argument failed with exit code $($process.ExitCode). $errorText $stdOutText"
    }
    if (Test-Path -LiteralPath $errorPath) {
        Remove-Item -LiteralPath $errorPath -Force
    }
    return (Get-Content -LiteralPath $OutputPath -Raw)
}

# Copy only the executable into an otherwise empty directory. This is the
# executable form of the single-file contract: --version and payload extraction
# must both work without any sibling files. The manifest requires an
# administrator token on normal launch, so use the RunAsInvoker compatibility
# layer just for these non-privileged CLI smoke calls.
$smokeRoot = Join-Path ([IO.Path]::GetTempPath()) ('WindowsMonitor-release-' + [Guid]::NewGuid().ToString('N'))
$hadCompatLayer = Test-Path Env:__COMPAT_LAYER
$previousCompatLayer = $env:__COMPAT_LAYER
try {
    New-Item -ItemType Directory -Path $smokeRoot -Force | Out-Null
    $smokeExe = Join-Path $smokeRoot 'WindowsMonitor.exe'
    Copy-Item -LiteralPath $exePath -Destination $smokeExe
    $env:__COMPAT_LAYER = 'RunAsInvoker'

    $versionText = (Invoke-WindowsMonitorCli -Executable $smokeExe -Argument '--version' -OutputPath (Join-Path $smokeRoot 'version.txt')).Trim()
    if ($versionText -ne "WindowsMonitor $version") {
        throw "Unexpected --version output: '$versionText'"
    }

    $helperPath = (Invoke-WindowsMonitorCli -Executable $smokeExe -Argument '--prepare-temperature' -OutputPath (Join-Path $smokeRoot 'temperature.txt')).Trim()
    if ([string]::IsNullOrWhiteSpace($helperPath) -or -not (Test-Path -LiteralPath $helperPath -PathType Leaf)) {
        throw "The embedded temperature helper was not extracted correctly: '$helperPath'"
    }
    $payloadDirectory = Split-Path -Parent $helperPath
    foreach ($payloadName in @('WindowsMonitor.SensorHost.exe', 'LibreHardwareMonitorLib.dll', 'HidSharp.dll')) {
        if (-not (Test-Path -LiteralPath (Join-Path $payloadDirectory $payloadName) -PathType Leaf)) {
            throw "The extracted temperature payload is missing $payloadName"
        }
    }
    Write-Host "Single-file smoke test passed: embedded temperature payload extracted to $helperPath"

    $vntServicePath = (Invoke-WindowsMonitorCli -Executable $smokeExe -Argument '--prepare-vnt' -OutputPath (Join-Path $smokeRoot 'vnt.txt')).Trim()
    if ([string]::IsNullOrWhiteSpace($vntServicePath) -or -not (Test-Path -LiteralPath $vntServicePath -PathType Leaf)) {
        throw "The embedded VNT service was not extracted correctly: '$vntServicePath'"
    }
    $expectedVntHash = (Get-FileHash -LiteralPath (Join-Path $root 'third_party\vnt\vnt2_web.exe') -Algorithm SHA256).Hash.ToLowerInvariant()
    $extractedVntHash = (Get-FileHash -LiteralPath $vntServicePath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($extractedVntHash -ne $expectedVntHash) {
        throw "The extracted VNT service does not match third_party\vnt\vnt2_web.exe ($extractedVntHash)."
    }
    Write-Host "Single-file smoke test passed: embedded VNT service extracted to $vntServicePath"
} finally {
    if ($hadCompatLayer) {
        $env:__COMPAT_LAYER = $previousCompatLayer
    } else {
        Remove-Item Env:__COMPAT_LAYER -ErrorAction SilentlyContinue
    }
    if (Test-Path -LiteralPath $smokeRoot) {
        Remove-Item -LiteralPath $smokeRoot -Recurse -Force
    }
}

New-Item -ItemType Directory -Path $DistDir -Force | Out-Null
$artifactName = "WindowsMonitor-$version-win-x64.exe"
$artifactPath = Join-Path $DistDir $artifactName
Copy-Item -LiteralPath $exePath -Destination $artifactPath -Force

$artifactSha256 = (Get-FileHash -LiteralPath $artifactPath -Algorithm SHA256).Hash.ToLowerInvariant()
$checksumLines = @("$artifactSha256  $artifactName")
$checksumPath = Join-Path $DistDir 'SHA256SUMS'
[IO.File]::WriteAllText($checksumPath, (($checksumLines -join "`n") + "`n"), [Text.Encoding]::ASCII)

# Keep license material next to the binary, and provide a single archive that
# can be attached to a GitHub Release (release attachments cannot be folders).
$licenseArchiveName = "WindowsMonitor-$version-win-x64-licenses.zip"
$licenseArchivePath = Join-Path $DistDir $licenseArchiveName
$licenseFiles = @(
    'third_party\librehardwaremonitor\LICENSE-HidSharp.txt',
    'third_party\librehardwaremonitor\LICENSE-LibreHardwareMonitor.txt',
    'third_party\librehardwaremonitor\LICENSE-Microsoft-MIT.txt',
    'third_party\vnt\LICENSE',
    'resources\fonts\OFL-Inter.txt',
    'resources\fonts\OFL-NotoSansSC.txt'
)
$licenseBundle = Join-Path $DistDir 'license-bundle'
if (Test-Path -LiteralPath $licenseBundle) {
    Remove-Item -LiteralPath $licenseBundle -Recurse -Force
}
New-Item -ItemType Directory -Path $licenseBundle -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $licenseBundle 'LICENSE') -Force
Copy-Item -LiteralPath (Join-Path $root 'THIRD_PARTY_NOTICES.md') -Destination (Join-Path $licenseBundle 'THIRD_PARTY_NOTICES.md') -Force
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $DistDir 'LICENSE') -Force
Copy-Item -LiteralPath (Join-Path $root 'THIRD_PARTY_NOTICES.md') -Destination (Join-Path $DistDir 'THIRD_PARTY_NOTICES.md') -Force
foreach ($relativeLicense in $licenseFiles) {
    $sourceLicense = Join-Path $root $relativeLicense
    if (-not (Test-Path -LiteralPath $sourceLicense -PathType Leaf)) {
        throw "Required license text was not found: $sourceLicense"
    }
    $bundledLicense = Join-Path $licenseBundle $relativeLicense
    New-Item -ItemType Directory -Path (Split-Path -Parent $bundledLicense) -Force | Out-Null
    Copy-Item -LiteralPath $sourceLicense -Destination $bundledLicense -Force
}
if (Test-Path -LiteralPath $licenseArchivePath) {
    Remove-Item -LiteralPath $licenseArchivePath -Force
}
Compress-Archive -Path (Join-Path $licenseBundle '*') -DestinationPath $licenseArchivePath -CompressionLevel Optimal
Remove-Item -LiteralPath $licenseBundle -Recurse -Force

$headCommit = (& git rev-parse HEAD).Trim()
$dirtyAtEnd = @(& git status --porcelain).Count -gt 0
$tagsAtEnd = @(& git tag --points-at HEAD)
$tagValue = $null
if ($tagsAtEnd -contains $tag) {
    $tagValue = $tag
}
$compilerLine = (& g++ --version | Select-Object -First 1)
$cmakeLine = (& cmake --version | Select-Object -First 1)
$metadata = [ordered]@{
    product = 'WindowsMonitor'
    version = $version
    file = $artifactName
    target = 'windows-x64'
    sizeBytes = (Get-Item -LiteralPath $artifactPath).Length
    sha256 = $artifactSha256
    commit = $headCommit
    tag = $tagValue
    dirty = $dirtyAtEnd
    requiresAdministrator = $true
    builtAtUtc = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ')
    compiler = "$compilerLine".Trim()
    cmake = "$cmakeLine".Trim()
    imports = $imports
}
$metadataPath = Join-Path $DistDir "WindowsMonitor-$version-win-x64.release.json"
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText($metadataPath, (($metadata | ConvertTo-Json -Depth 5) + "`n"), $utf8NoBom)

Write-Host ''
Write-Host "Release artifact: $artifactPath"
Write-Host "SHA-256:         $artifactSha256"
Write-Host "Checksums:       $checksumPath"
Write-Host "Metadata:        $metadataPath"
if ($dirtyAtEnd) {
    Write-Warning 'The artifact was built from a dirty working tree and is not a formal release.'
}
