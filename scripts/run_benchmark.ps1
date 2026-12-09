param(
    [string]$BuildDirectory = ".\build\Release",
    [string]$OutputPath = ".\results\benchmark.csv",
    [int]$Steps = 1000,
    [int]$Repetitions = 3,
    [string]$GridSizes = "100,250,500",
    [string]$Threads = "1,2,4,8",
    [switch]$AllScenarios
)

$ErrorActionPreference = "Stop"
$executable = Join-Path $BuildDirectory "traffic_benchmark.exe"
if (-not (Test-Path $executable)) {
    throw "Benchmark executable not found: $executable. Build the traffic_benchmark target first."
}

$outputDirectory = Split-Path -Parent $OutputPath
if ($outputDirectory -and -not (Test-Path $outputDirectory)) {
    New-Item -ItemType Directory -Path $outputDirectory | Out-Null
}

$arguments = @(
    "--steps", $Steps,
    "--repetitions", $Repetitions,
    "--grid-sizes", $GridSizes,
    "--threads", $Threads,
    "--output", $OutputPath
)
if ($AllScenarios) {
    $arguments += "--all-scenarios"
}

& $executable @arguments
if ($LASTEXITCODE -ne 0) {
    throw "Benchmark failed with exit code $LASTEXITCODE."
}
