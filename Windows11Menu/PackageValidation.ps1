# Shared read-only validation for build, release and regression tests.
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Get-UpstreamVersion {
    param([string]$Repo)
    $header = Get-Content -LiteralPath (Join-Path $Repo 'C/7zVersion.h') -Raw
    if ($header -notmatch '(?m)^#define[ 	]+MY_VERSION_NUMBERS[ 	]+"([0-9]+\.[0-9]{2})"') {
        throw 'Could not read the upstream 7-Zip version from C/7zVersion.h.'
    }
    return $Matches[1]
}

function Get-RuntimeRootFiles {
    '7z.dll','7z.exe','7zG.exe','7zFM.exe','7z.sfx','7zCon.sfx','7-zip.chm','License.txt'
}

function Get-BundleArtifactNames {
    '7-Zip-Menu-x64.msix', '7-Zip-Menu.cer', '7-Zip-Menu-x64-Setup.exe', '7-Zip-Menu-x64.msi'
}
if (!('SevenZip.BundleResources' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
namespace SevenZip {
    public static class BundleResources {
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        static extern IntPtr LoadLibraryEx(string path, IntPtr file, uint flags);
        [DllImport("kernel32.dll", SetLastError = true)]
        static extern IntPtr FindResource(IntPtr module, IntPtr name, IntPtr type);
        [DllImport("kernel32.dll", SetLastError = true)]
        static extern uint SizeofResource(IntPtr module, IntPtr resource);
        [DllImport("kernel32.dll", SetLastError = true)]
        static extern IntPtr LoadResource(IntPtr module, IntPtr resource);
        [DllImport("kernel32.dll")]
        static extern IntPtr LockResource(IntPtr resource);
        [DllImport("kernel32.dll")]
        static extern bool FreeLibrary(IntPtr module);
        [StructLayout(LayoutKind.Sequential)]
        struct FileInfo {
            public uint size;
            public IntPtr path, file, subject;
        }
        [StructLayout(LayoutKind.Sequential)]
        struct TrustData {
            public uint size;
            public IntPtr policy, sip;
            public uint uiChoice, revocationChecks, unionChoice;
            public IntPtr file;
            public uint stateAction;
            public IntPtr state, url;
            public uint providerFlags, uiContext;
            public IntPtr signatureSettings;
        }
        [DllImport("wintrust.dll", ExactSpelling = true)]
        static extern int WinVerifyTrust(IntPtr window, ref Guid action, ref TrustData data);
        public static int VerifySignature(string path) {
            IntPtr text = Marshal.StringToCoTaskMemUni(path);
            IntPtr file = Marshal.AllocCoTaskMem(Marshal.SizeOf(typeof(FileInfo)));
            Guid action = new Guid("00AAC56B-CD44-11d0-8CC2-00C04FC295EE");
            TrustData data = new TrustData();
            try {
                FileInfo info = new FileInfo();
                info.size = (uint)Marshal.SizeOf(typeof(FileInfo));
                info.path = text;
                Marshal.StructureToPtr(info, file, false);
                data.size = (uint)Marshal.SizeOf(typeof(TrustData));
                data.uiChoice = 2; // WTD_UI_NONE
                data.unionChoice = 1; // WTD_CHOICE_FILE
                data.file = file;
                data.stateAction = 1; // WTD_STATEACTION_VERIFY
                data.providerFlags = 0x10; // WTD_REVOCATION_CHECK_NONE
                return WinVerifyTrust(new IntPtr(-1), ref action, ref data);
            } finally {
                data.stateAction = 2; // WTD_STATEACTION_CLOSE
                WinVerifyTrust(new IntPtr(-1), ref action, ref data);
                Marshal.FreeCoTaskMem(file);
                Marshal.FreeCoTaskMem(text);
            }
        }
        public static byte[] Read(string path, int id) {
            IntPtr module = LoadLibraryEx(path, IntPtr.Zero, 0x22);
            if (module == IntPtr.Zero) throw new Win32Exception();
            try {
                IntPtr resource = FindResource(module, (IntPtr)id, (IntPtr)10);
                if (resource == IntPtr.Zero) throw new Win32Exception();
                uint size = SizeofResource(module, resource);
                IntPtr data = LockResource(LoadResource(module, resource));
                if (size == 0 || data == IntPtr.Zero) throw new InvalidOperationException("Empty installer resource");
                byte[] bytes = new byte[checked((int)size)];
                Marshal.Copy(data, bytes, 0, bytes.Length);
                return bytes;
            } finally { FreeLibrary(module); }
        }
    }
}
'@
}

function Get-PortableExecutableMachine {
    param([string]$Path)
    $stream = [IO.File]::OpenRead($Path)
    try {
        $reader = [IO.BinaryReader]::new($stream)
        if ($stream.Length -lt 64 -or $reader.ReadUInt16() -ne 0x5A4D) { throw "Invalid PE file: $Path" }
        $stream.Position = 60
        $offset = $reader.ReadUInt32()
        if ($offset -lt 64 -or $offset -gt ($stream.Length - 6)) { throw "Invalid PE file: $Path" }
        $stream.Position = $offset
        if ($reader.ReadUInt32() -ne 0x4550) { throw "Invalid PE file: $Path" }
        $reader.ReadUInt16()
    } finally { $stream.Dispose() }
}

function Get-PackageIdentity {
    param([Parameter(Mandatory)][string]$Path)
    $zip = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        $entry = $zip.GetEntry('AppxManifest.xml')
        if (!$entry) { throw 'MSIX has no AppxManifest.xml.' }
        $stream = $entry.Open()
        try {
            $manifest = [xml]::new()
            $manifest.XmlResolver = $null
            $manifest.Load($stream)
            [pscustomobject]@{
                Name = [string]$manifest.Package.Identity.Name
                Publisher = [string]$manifest.Package.Identity.Publisher
                Version = [version]$manifest.Package.Identity.Version
                Architecture = [string]$manifest.Package.Identity.ProcessorArchitecture
            }
        } finally { $stream.Dispose() }
    } finally { $zip.Dispose() }
}

function Get-BytesSha256 {
    param([byte[]]$Bytes)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { [BitConverter]::ToString($sha.ComputeHash($Bytes)).Replace('-', '') }
    finally { $sha.Dispose() }
}

function Assert-BundleSignature {
    param([string]$Path, [string]$Thumbprint, [bool]$RequireTimestamp = $true)
    $signature = Get-AuthenticodeSignature -LiteralPath $Path
    $trustStatus = [SevenZip.BundleResources]::VerifySignature([IO.Path]::GetFullPath($Path))
    # Self-signed builds may lack machine trust. Accept only that precise trust
    # error, with the expected signer pinned; never accept generic UnknownError.
    $untrustedSelfSigned = $trustStatus -eq [Convert]::ToInt32('800B0109', 16) -and
        $signature.SignerCertificate -and
        $signature.SignerCertificate.Subject -eq $signature.SignerCertificate.Issuer
    if (($trustStatus -ne 0 -and !$untrustedSelfSigned) -or !$signature.SignerCertificate -or
        $signature.SignerCertificate.Thumbprint -ne $Thumbprint) {
        throw "Signature validation failed for $Path (status=$($signature.Status), WinTrust=$($trustStatus.ToString('X8')))."
    }
    if ($RequireTimestamp -and !$signature.TimeStamperCertificate) {
        throw "A timestamp is required for release: $Path"
    }
}

function Assert-ReleaseBundle {
    param([Parameter(Mandatory)][string]$Directory, [bool]$RequireTimestamp = $true)
    $package = Join-Path $Directory '7-Zip-Menu-x64.msix'
    $setup = Join-Path $Directory '7-Zip-Menu-x64-Setup.exe'
    $certFile = Join-Path $Directory '7-Zip-Menu.cer'
    $msi = Join-Path $Directory '7-Zip-Menu-x64.msi'
    foreach ($file in $package, $setup, $certFile, $msi) {
        if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Missing bundle file: $file" }
    }
    $identity = Get-PackageIdentity $package
    $cert = [Security.Cryptography.X509Certificates.X509Certificate2]::new($certFile)
    try {
        if ($identity.Name -ne 'Local.SevenZip.ExplorerMenu' -or $identity.Architecture -ne 'x64' -or
            $identity.Publisher -ne $cert.Subject) { throw 'MSIX identity does not match the project/certificate.' }
        Assert-BundleSignature $package $cert.Thumbprint $RequireTimestamp
        Assert-BundleSignature $setup $cert.Thumbprint $RequireTimestamp
        Assert-BundleSignature $msi $cert.Thumbprint $RequireTimestamp
        if ((Get-BytesSha256 ([SevenZip.BundleResources]::Read($setup, 201))) -ne
            (Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash) {
            throw 'Setup embedded MSIX differs from the release MSIX. Rebuild without -SkipSetup.'
        }
        if ((Get-BytesSha256 ([SevenZip.BundleResources]::Read($setup, 202))) -ne
            (Get-FileHash -LiteralPath $certFile -Algorithm SHA256).Hash) {
            throw 'Setup embedded certificate differs from the release certificate.'
        }
        if ([version](Get-Item -LiteralPath $setup).VersionInfo.FileVersion -ne $identity.Version) {
            throw 'Setup file version differs from the MSIX version.'
        }
        return $identity
    } finally { $cert.Dispose() }
}

function Test-ClassicProduct {
    param($Entry)
    if ($Entry.Publisher -ne 'Igor Pavlov' -or
        $Entry.DisplayName -cnotmatch '^7-Zip ([0-9]{1,2})\.([0-9]{2})( \(x64\)| \(x64 edition\)| \(x86\))?$') { return $false }
    $suffix = $Matches[3]
    $location = $Entry.InstallLocation
    if ($Entry.PSChildName -eq '7-Zip') {
        if ($suffix -eq ' (x64 edition)') { return $false }
    } else {
        if ($suffix -and $suffix -ne ' (x64 edition)') { return $false }
        $arch = if ($suffix) { '2' } else { '1' }
        $id = '{23170F69-40C1-270' + $arch + '-' + $Matches[1].PadLeft(2,'0') + $Matches[2] + '-000001000000}'
        if ($Entry.PSChildName -ne $id) { return $false }
        if (!$location) {
            $view = if ($suffix) { 'Registry64' } else { 'Registry32' }
            $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey('LocalMachine', $view)
            try {
                $key = $base.OpenSubKey('Software\7-Zip')
                if ($key) {
                    try { $location = $key.GetValue($(if ($suffix) { 'Path64' } else { 'Path32' })) }
                    finally { $key.Dispose() }
                }
            } finally { $base.Dispose() }
        }
    }
    if ($location -notmatch '^[A-Za-z]:\\.') { return $false }
    $file = Get-Item -LiteralPath (Join-Path $location '7zFM.exe') -ErrorAction SilentlyContinue
    return ($file -and !$file.PSIsContainer -and !($file.Attributes -band [IO.FileAttributes]::ReparsePoint))
}
