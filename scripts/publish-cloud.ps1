<#
.SYNOPSIS
Puts the files of a release into the KuroCat folder on the cloud disk.

.DESCRIPTION
Needs PowerShell 7 or newer (pwsh): Windows PowerShell 5.1 cannot send the MKCOL request.
Reads the release with the tag -Tag from the GitHub repository, downloads the files of the
release, checks each of them against the SHA-256 that GitHub published for it, uploads them to
KuroCat/releases/<tag>/ in the cloud folder and reads every file back to check it once more.
The program takes new versions from GitHub or from this folder; it installs a file only when its
SHA-256 is the one GitHub published, so a file in the folder is of use only when it is the same
file as in the release.

.PARAMETER Tag
The tag of the release, for example v1.8.9.

.PARAMETER Repository
The repository of the releases. The default is the repository of this build.

.PARAMETER AssetName
Only these files of the release. The default is every file of the release.

.PARAMETER Source
Also makes an archive of the sources of the given commit (the default is HEAD of the repository
that contains this script) and puts it into the folder as KuroCat-<version>-source.zip.

.PARAMETER GitHubProxy
    The proxy for the two requests to GitHub (the list of files and the download), for example
    http://127.0.0.1:2080. The default is no proxy. The cloud disk is always asked directly.

.PARAMETER Token
The public link of the cloud folder. Anyone who has the link can put files into the folder and
replace them; that is why the program never trusts a file from it without GitHub's SHA-256.

.EXAMPLE
pwsh -File scripts\publish-cloud.ps1 -Tag v1.8.9

.EXAMPLE
pwsh -File scripts\publish-cloud.ps1 -Tag v1.8.9 -AssetName KuroCat.exe -Source
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Tag,
    [string]$Repository = 'b0numn0cte/KuroCat',
    [string[]]$AssetName,
    [switch]$Source,
    [string]$SourceCommit = 'HEAD',
    [string]$GitHubProxy = '',
    [string]$Token = 'Zbgep3bKjTZij39',
    [string]$CloudHost = 'cloud01.gov35.ru',
    [string]$Folder = 'KuroCat',
    [string]$WorkDir = (Join-Path $env:TEMP 'kurocat-publish')
)

$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

if ($Tag -notmatch '^v?\d+\.\d+[A-Za-z0-9._-]*$' -or $Tag.Length -gt 40 -or $Tag.StartsWith('.')) {
    throw "The tag '$Tag' cannot be a name of a folder: it may hold Latin letters, digits, dots, underscores and hyphens only, and it must begin with its version."
}

function Get-Sha256([string]$Path) {
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

# Reads the release: the files with the SHA-256 and the size GitHub states for each.
# The requests to GitHub go through the proxy when one is given; the cloud disk is asked directly.
$gh = @{}
if ($GitHubProxy) { $gh.Proxy = $GitHubProxy }
$release = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repository/releases/tags/$Tag" -Headers @{ 'User-Agent' = 'KuroCat-publish' } -TimeoutSec 60 @gh
if (-not $release.assets) { throw "The release $Tag has no files." }
$assets = @($release.assets | Where-Object { -not $AssetName -or $AssetName -contains $_.name })
if (-not $assets) { throw "None of the named files is in the release $Tag." }

$webdav = "https://$CloudHost/public.php/webdav/"
$auth = [Convert]::ToBase64String([Text.Encoding]::ASCII.GetBytes("${Token}:"))
$headers = @{ Authorization = "Basic $auth" }

function New-CloudFolder([string]$Name) {
    try { Invoke-WebRequest -Uri ($webdav + $Name) -CustomMethod MKCOL -Headers $headers -UseBasicParsing -UserAgent 'KuroCat-publish' -TimeoutSec 60 | Out-Null; return 'created' }
    catch { if ([int]$_.Exception.Response.StatusCode -eq 405) { return 'exists' } else { throw } }
}
function Get-CloudFile([string]$Name, [string]$OutFile) {
    Invoke-WebRequest -Uri ($webdav + $Name) -Headers $headers -OutFile $OutFile -UseBasicParsing -UserAgent 'KuroCat-publish' -TimeoutSec 600 | Out-Null
}
function Send-CloudFile([string]$Name, [string]$InFile, [string]$ContentType) {
    Invoke-WebRequest -Uri ($webdav + $Name) -Method Put -Headers $headers -InFile $InFile -ContentType $ContentType -UseBasicParsing -UserAgent 'KuroCat-publish' -TimeoutSec 600 | Out-Null
}

New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
foreach ($dir in "$Folder/", "$Folder/releases/", "$Folder/releases/$Tag/") {
    Write-Host "Folder $dir on the cloud disk: $(New-CloudFolder $dir)"
}

$failures = 0
$report = foreach ($asset in $assets) {
    $expected = ([string]$asset.digest -replace '^sha256:', '').ToLowerInvariant()
    $file = Join-Path $WorkDir $asset.name
    $row = [ordered]@{ File = $asset.name; Bytes = [long]$asset.size; Download = ''; GitHub = ''; Cloud = '' }
    try {
        Invoke-WebRequest -Uri ("https://github.com/$Repository/releases/download/$Tag/" + $asset.name) -OutFile $file -UseBasicParsing -UserAgent 'KuroCat-publish' -TimeoutSec 600 @gh | Out-Null
        $row.Download = 'downloaded'
        $local = Get-Sha256 $file
        $row.GitHub = if ($local -eq $expected) { 'matches' } else { 'DIFFERS' }
        if ($local -eq $expected) {
            $type = if ($asset.content_type) { [string]$asset.content_type } else { 'application/octet-stream' }
            Send-CloudFile "$Folder/releases/$Tag/$($asset.name)" $file $type
            $back = "$file.back"
            Get-CloudFile "$Folder/releases/$Tag/$($asset.name)" $back
            $row.Cloud = if ((Get-Sha256 $back) -eq $expected) { 'matches' } else { 'DIFFERS' }
            Remove-Item -LiteralPath $back -Force
        }
    } catch {
        $row.Download = "failed: $($_.Exception.Message)"
    }
    if ($row.GitHub -ne 'matches' -or $row.Cloud -ne 'matches') { $failures++ }
    [pscustomobject]$row
}
$report | Format-Table -AutoSize | Out-String | Write-Host

if ($Source) {
    $scriptRoot = Split-Path -Parent $PSScriptRoot
    $version = $Tag -replace '^[vV]', ''
    $zip = Join-Path $WorkDir "KuroCat-$version-source.zip"
    $archive = & git -C $scriptRoot archive --format=zip -o $zip $SourceCommit 2>&1
    if ($LASTEXITCODE -ne 0) { throw "git archive failed: $archive" }
    $zipHash = Get-Sha256 $zip
    Send-CloudFile "$Folder/$(Split-Path -Leaf $zip)" $zip 'application/zip'
    $back = "$zip.back"
    Get-CloudFile "$Folder/$(Split-Path -Leaf $zip)" $back
    $same = (Get-Sha256 $back) -eq $zipHash
    Remove-Item -LiteralPath $back -Force
    Write-Host "Sources $version ($SourceCommit): $(Split-Path -Leaf $zip), on the cloud disk: $(if ($same) { 'matches' } else { 'DIFFERS' })"
    if (-not $same) { $failures++ }
}

if ($failures) { throw "$failures file(s) could not be put into the folder as checked copies." }
Write-Host "Done: $($assets.Count) file(s) of $Tag are in $Folder/releases/$Tag/ on $CloudHost and each of them is the file of the release."
