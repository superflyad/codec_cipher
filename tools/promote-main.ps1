param(
    [string]$PreflightBranch = 'task/preflight',
    [switch]$CheckOnly
)

$ErrorActionPreference = 'Stop'

function Invoke-Checked([string]$program, [string[]]$arguments) {
    $result = & $program @arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$program $($arguments -join ' ') failed with exit code $LASTEXITCODE"
    }
    return $result
}

if ((Invoke-Checked git @('branch', '--show-current')).Trim() -ne 'main') {
    throw 'Check out the local main branch before promotion.'
}
if (Invoke-Checked git @('status', '--porcelain')) {
    throw 'Commit or discard local changes before promotion.'
}

$head = (Invoke-Checked git @('rev-parse', 'HEAD')).Trim()
$remotePreflight = [string](Invoke-Checked git @('ls-remote', 'origin', "refs/heads/$PreflightBranch"))
if (-not $remotePreflight -or $remotePreflight.Split("`t")[0] -ne $head) {
    throw "The remote $PreflightBranch branch does not point to $head."
}

$runs = Invoke-Checked gh @('run', 'list', '--workflow', 'ci.yml', '--branch',
    $PreflightBranch, '--limit', '20', '--json', 'databaseId,headSha,status,conclusion') |
    ConvertFrom-Json
$run = $runs | Where-Object { $_.headSha -eq $head } |
    Sort-Object databaseId -Descending | Select-Object -First 1
if (-not $run -or $run.status -ne 'completed' -or $run.conclusion -ne 'success') {
    throw "The exact commit $head has no successful completed preflight CI run."
}

$jobs = (Invoke-Checked gh @('run', 'view', [string]$run.databaseId, '--json', 'jobs') |
    ConvertFrom-Json).jobs
$required = @(
    'build (windows-latest)', 'build (macos-latest)', 'build (ubuntu-latest)',
    'file-sanitizers', 'codeql-cpp', 'desktop-windows', 'desktop-macos', 'desktop-linux',
    'desktop-windows-clean-smoke', 'desktop-macos-clean-smoke',
    'desktop-linux-clean-smoke'
)
foreach ($name in $required) {
    $matching = @($jobs | Where-Object { $_.name -eq $name -and $_.conclusion -eq 'success' })
    if ($matching.Count -ne 1) { throw "Required preflight job did not pass: $name" }
}

Invoke-Checked git @('fetch', 'origin', 'main') | Out-Null
& git merge-base --is-ancestor origin/main HEAD
if ($LASTEXITCODE -ne 0) { throw 'Local main is not a fast-forward of origin/main.' }

Write-Output "Preflight passed for $head in run $($run.databaseId)."
if (-not $CheckOnly) {
    Write-Output 'Pushing the verified commit to main.'
    Invoke-Checked git @('push', 'origin', 'HEAD:main')
}
