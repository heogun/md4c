#!/bin/sh
# cov-build로 빌드 과정을 수집한 뒤 Coverity Scan에 제출할 압축 파일을 만든다. 제출 방법은
# https://scan.coverity.com 에서 확인할 수 있다.

set -e

# 정적 분석에 필요한 cov-build가 실행 경로에 있는지 확인한다.
if ! which cov-build; then
    echo "Utility cov-build not found in PATH."
    exit 1
fi

# Ninja를 우선 사용하고 없으면 make에 맞는 CMake 생성기를 고른다.
if which ninja; then
    BUILD_TOOL=ninja
    GENERATOR=Ninja
elif which make; then
    BUILD_TOOL=make
    GENERATOR="MSYS Makefiles"
else
    echo "No suitable build system found."
    exit 1
fi

# 사용 가능한 압축 도구에 맞춰 ZIP 생성 명령을 정한다.
if which 7za; then
    MKZIP="7za a -r -mx9"
elif which 7z; then
    MKZIP="7z a -r -mx9"
elif which zip; then
    MKZIP="zip -r"
else
    echo "No suitable zip utility found"
    exit 1
fi

# 어디에서 스크립트를 실행해도 상대 경로의 기준은 프로젝트 루트로 맞춘다.
cd `dirname "$0"`/..

CWD=`pwd`
ROOT_DIR="$CWD"
BUILD_DIR="$CWD/coverity"
OUTPUT="$CWD/cov-int.zip"

# 실행 위치가 맞는지 확인하고 기존 빌드 폴더나 압축 파일이 있으면 덮어쓰지 않고 중단한다.
if [ ! -x "$ROOT_DIR/scripts/coverity.sh" ]; then
    echo "There is some path mismatch."
    exit 1
fi
if [ -e "$BUILD_DIR" ]; then
    echo "Path $BUILD_DIR already exists. Delete it and retry."
    exit 1
fi
if [ -e "$OUTPUT" ]; then
    echo "Path $OUTPUT already exists. Delete it and retry."
    exit 1
fi

# 별도 디렉터리에서 빌드 과정을 기록하고 분석에 필요한 cov-int만 압축한다.
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"
cmake -G "$GENERATOR" "$ROOT_DIR"
cov-build --dir cov-int "$BUILD_TOOL"
$MKZIP "$OUTPUT" "cov-int"
cd "$ROOT_DIR"
rm -rf "$BUILD_DIR"
