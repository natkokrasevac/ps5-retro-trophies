<#
  ps5-retro-trophies — Windows Docker build wrapper.
  Copyright (C) 2026 natko
  SPDX-License-Identifier: GPL-3.0-or-later
#>
#requires -Version 5.1
param(
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$repo  = Split-Path -Parent $MyInvocation.MyCommand.Path
$sdk   = if ($env:PS5_PAYLOAD_SDK) { $env:PS5_PAYLOAD_SDK } else { Join-Path (Split-Path -Parent $repo) "ps5-payload-sdk" }
$image = if ($env:PS5_DEV_IMAGE) { $env:PS5_DEV_IMAGE } else { "ps5-payload-dev:latest" }
$argsList = if ($Clean) { "--clean" } else { "" }

& docker run --rm `
    -v "${repo}:/work" `
    -v "${sdk}:/sdk:ro" `
    -w /work `
    -e PS5_PAYLOAD_SDK=/sdk `
    $image `
    bash -lc "bash scripts/build.sh $argsList"

if ($LASTEXITCODE -ne 0) {
    throw "Docker build failed with exit code $LASTEXITCODE"
}
