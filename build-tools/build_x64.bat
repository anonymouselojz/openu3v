@echo off
REM ============================================================
REM  U3V SDK - Linux x86_64 build (Ubuntu 22.04, via Docker)
REM  One-click: builds Docker image, compiles, packages output.
REM  Output: dist\ubuntu22.04-x64\
REM ============================================================
setlocal

REM Repo root is parent of this script directory
pushd "%~dp0\.."
set "REPO_ROOT=%CD%"
popd

set "IMAGE_TAG=u3v-builder:linux-x64"

echo.
echo === U3V Linux x86_64 Build ===
echo Repo root: %REPO_ROOT%
echo.

REM --- Sanity checks ---
where docker >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Docker not found in PATH. Start Docker Desktop and retry.
    exit /b 1
)
docker info >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Docker daemon not running. Start Docker Desktop and wait until ready.
    exit /b 1
)

REM --- Build the image (cached after first run) ---
echo === Step 1/2: Build Docker image (%IMAGE_TAG%) ===
docker build -t %IMAGE_TAG% -f "%REPO_ROOT%\build-tools\Dockerfile.linux-x64" "%REPO_ROOT%\build-tools"
if errorlevel 1 (
    echo [ERROR] Docker image build failed.
    exit /b 1
)

REM --- Run the build inside the container ---
echo.
echo === Step 2/2: Compile + package ===
docker run --rm -v "%REPO_ROOT%":/src %IMAGE_TAG%
if errorlevel 1 (
    echo [ERROR] Build inside container failed.
    exit /b 1
)

echo.
echo === SUCCESS ===
echo Output: %REPO_ROOT%\dist\ubuntu22.04-x64\
echo.
endlocal
