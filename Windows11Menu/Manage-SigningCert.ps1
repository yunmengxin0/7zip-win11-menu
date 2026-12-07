[CmdletBinding(DefaultParameterSetName = 'Status')]
param(
    [Parameter(ParameterSetName = 'Status')]
    [switch]$Status,

    [Parameter(ParameterSetName = 'Create', Mandatory)]
    [switch]$Create,

    [Parameter(ParameterSetName = 'Export', Mandatory)]
    [switch]$ExportPfx,

    [Parameter(ParameterSetName = 'Import', Mandatory)]
    [switch]$ImportPfx,

    [string]$Subject = 'CN=7-Zip Local Menu',
    [string]$Thumbprint,
    [int]$Years = 10,
    [int]$KeyLength = 3072,
    [string]$BackupPfxPath,
    [string]$PfxPath,
    [SecureString]$Password
)

$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))

function Test-CertExportable {
    param([System.Security.Cryptography.X509Certificates.X509Certificate2]$Cert)
    try {
        $rsa = [System.Security.Cryptography.X509Certificates.RSACertificateExtensions]::GetRSAPrivateKey($Cert)
        if ($rsa -is [System.Security.Cryptography.RSACng]) {
            $exportFlags = [System.Security.Cryptography.CngExportPolicies]::AllowExport -bor [System.Security.Cryptography.CngExportPolicies]::AllowPlaintextExport
            return (($rsa.Key.ExportPolicy -band $exportFlags) -ne 0)
        }
        if ($rsa -is [System.Security.Cryptography.RSACryptoServiceProvider]) {
            return [bool]$rsa.CspKeyContainerInfo.Exportable
        }
    } catch {}
    return $false
}

function Assert-OutsideRepo {
    param([string]$TargetPath)
    $full = [IO.Path]::GetFullPath($TargetPath)
    $repoPrefix = $repoRoot.TrimEnd('\') + '\'
    if ($full.StartsWith($repoPrefix, [StringComparison]::OrdinalIgnoreCase) -or
        $full.Equals($repoRoot, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to write private key backup inside the Git repository ($repoRoot). Choose a path outside the repo."
    }
}

function New-StrongPassword {
    $bytes = [byte[]]::new(24)
    $rng = [System.Security.Cryptography.RandomNumberGenerator]::Create()
    try { $rng.GetBytes($bytes) } finally { $rng.Dispose() }
    $plain = [Convert]::ToBase64String($bytes)
    $secure = ConvertTo-SecureString -String $plain -AsPlainText -Force
    return [pscustomobject]@{ Plain = $plain; Secure = $secure }
}

switch ($PSCmdlet.ParameterSetName) {
    'Status' {
        $certs = Get-ChildItem -Path Cert:\CurrentUser\My |
            Where-Object { $_.EnhancedKeyUsageList.ObjectId -contains '1.3.6.1.5.5.7.3.3' -and $_.Subject -eq $Subject } |
            Sort-Object NotAfter -Descending
        if (!$certs) {
            Write-Output "No code-signing certificates found in Cert:\CurrentUser\My for '$Subject'."
            return
        }
        foreach ($c in $certs) {
            [pscustomobject]@{
                Thumbprint    = $c.Thumbprint
                Subject       = $c.Subject
                NotBefore     = $c.NotBefore
                NotAfter      = $c.NotAfter
                HasPrivateKey = $c.HasPrivateKey
                Exportable    = Test-CertExportable $c
                Trusted       = Test-Path "Cert:\LocalMachine\TrustedPeople\$($c.Thumbprint)"
            }
        }
    }

    'Create' {
        if ($BackupPfxPath) { Assert-OutsideRepo $BackupPfxPath }
        $cert = New-SelfSignedCertificate `
            -Type CodeSigningCert `
            -Subject $Subject `
            -KeyAlgorithm RSA `
            -KeyLength $KeyLength `
            -KeyExportPolicy Exportable `
            -CertStoreLocation Cert:\CurrentUser\My `
            -HashAlgorithm SHA256 `
            -NotAfter (Get-Date).AddYears($Years) `
            -TextExtension '2.5.29.19={critical}{text}ca=0'

        Write-Output "Created exportable signing certificate:"
        Write-Output "  Thumbprint : $($cert.Thumbprint)"
        Write-Output "  Subject    : $($cert.Subject)"
        Write-Output "  ValidUntil : $($cert.NotAfter)"

        if ($BackupPfxPath) {
            $dir = Split-Path -Parent ([IO.Path]::GetFullPath($BackupPfxPath))
            if ($dir -and !(Test-Path -LiteralPath $dir)) {
                [void][IO.Directory]::CreateDirectory($dir)
            }
            $generatedPlain = $null
            if (!$Password) {
                $gen = New-StrongPassword
                $Password = $gen.Secure
                $generatedPlain = $gen.Plain
            }
            Export-PfxCertificate -Cert $cert -FilePath $BackupPfxPath -Password $Password -Force | Out-Null
            $cerBackup = [IO.Path]::ChangeExtension($BackupPfxPath, '.cer')
            Export-Certificate -Cert $cert -FilePath $cerBackup -Force | Out-Null
            Write-Output "  PFX Backup : $([IO.Path]::GetFullPath($BackupPfxPath))"
            Write-Output "  CER Backup : $([IO.Path]::GetFullPath($cerBackup))"
            if ($generatedPlain) {
                Write-Output "  PFX Password (save offline, shown once): $generatedPlain"
            }
        }
    }

    'Export' {
        if (!$BackupPfxPath) { throw 'Specify -BackupPfxPath outside the Git repository.' }
        Assert-OutsideRepo $BackupPfxPath
        $cert = Get-ChildItem -Path Cert:\CurrentUser\My | Where-Object {
            $_.EnhancedKeyUsageList.ObjectId -contains '1.3.6.1.5.5.7.3.3' -and (
                ($Thumbprint -and $_.Thumbprint -eq $Thumbprint) -or
                (!$Thumbprint -and $_.Subject -eq $Subject -and $_.HasPrivateKey -and (Test-CertExportable $_))
            )
        } | Sort-Object NotAfter -Descending | Select-Object -First 1
        if (!$cert) { throw "No exportable code-signing certificate found for '$Subject'." }
        if (!(Test-CertExportable $cert)) {
            throw "Certificate $($cert.Thumbprint) is marked NonExportable and cannot be backed up. Run with -Create to generate an exportable release certificate."
        }
        $dir = Split-Path -Parent ([IO.Path]::GetFullPath($BackupPfxPath))
        if ($dir -and !(Test-Path -LiteralPath $dir)) {
            [void][IO.Directory]::CreateDirectory($dir)
        }
        $generatedPlain = $null
        if (!$Password) {
            $gen = New-StrongPassword
            $Password = $gen.Secure
            $generatedPlain = $gen.Plain
        }
        Export-PfxCertificate -Cert $cert -FilePath $BackupPfxPath -Password $Password -Force | Out-Null
        $cerBackup = [IO.Path]::ChangeExtension($BackupPfxPath, '.cer')
        Export-Certificate -Cert $cert -FilePath $cerBackup -Force | Out-Null
        Write-Output "Exported $($cert.Thumbprint) to $([IO.Path]::GetFullPath($BackupPfxPath))"
        if ($generatedPlain) {
            Write-Output "PFX Password (save offline, shown once): $generatedPlain"
        }
    }

    'Import' {
        if (!$PfxPath -or !(Test-Path -LiteralPath $PfxPath)) {
            throw "PFX file not found: $PfxPath"
        }
        if (!$Password) {
            $Password = Read-Host -Prompt 'Enter PFX password' -AsSecureString
        }
        $imported = Import-PfxCertificate -FilePath $PfxPath -CertStoreLocation Cert:\CurrentUser\My -Password $Password -Exportable
        Write-Output "Imported certificate $($imported.Thumbprint) ($($imported.Subject), valid until $($imported.NotAfter))."
    }
}
