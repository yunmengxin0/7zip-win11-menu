function Add-ArchiveFileTypes {
    param([xml]$Manifest, [string]$Runtime)

    if (!('SevenZipMenu.ArchiveResources' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;

namespace SevenZipMenu
{
    public static class ArchiveResources
    {
        private const uint LoadLibraryAsDataFile = 0x00000002;
        private const uint IconTypesResource = 100;

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr LoadLibraryEx(string path, IntPtr file, uint flags);

        [DllImport("kernel32.dll")]
        private static extern bool FreeLibrary(IntPtr module);

        [DllImport("user32.dll", CharSet = CharSet.Unicode)]
        private static extern int LoadString(IntPtr module, uint id, StringBuilder buffer, int capacity);

        public static string ReadIconTypes(string path)
        {
            IntPtr module = LoadLibraryEx(path, IntPtr.Zero, LoadLibraryAsDataFile);
            if (module == IntPtr.Zero)
                throw new Win32Exception(Marshal.GetLastWin32Error(), path);

            try
            {
                var buffer = new StringBuilder(4096);
                int length = LoadString(module, IconTypesResource, buffer, buffer.Capacity);
                if (length == buffer.Capacity - 1)
                    throw new InvalidOperationException("Archive format resource exceeds the buffer: " + path);
                return buffer.ToString();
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

    # The 7-Zip System page reads the same icon type resources.
    $types = foreach ($file in '7z.dll', '7zFM.exe') {
        $resource = [SevenZipMenu.ArchiveResources]::ReadIconTypes((Join-Path $Runtime $file))
        foreach ($entry in ($resource -split '\s+')) {
            if ($entry -match '^([a-z0-9]+)(?::[0-9]*)?$') { $Matches[1].ToLowerInvariant() }
        }
    }
    $types = @($types | Sort-Object -Unique)
    if (!$types -or 'zip' -notin $types -or '7z' -notin $types -or 'rar' -notin $types) {
        throw 'The 7-Zip runtime is missing its archive file association resources.'
    }

    $uap = 'http://schemas.microsoft.com/appx/manifest/uap/windows10'
    $supported = $Manifest.GetElementsByTagName('SupportedFileTypes', $uap)[0]
    foreach ($type in $types) {
        $node = $Manifest.CreateElement('uap', 'FileType', $uap)
        $node.InnerText = ".$type"
        [void]$supported.AppendChild($node)
    }
}
