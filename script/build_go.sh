#!/bin/bash
set -e

source "$(dirname "$0")/go_core.sh"
TAGS="$CORE_DESKTOP_TAGS"

rm -rf "$DEST"
mkdir -p "$DEST"

# NO_UPDATER: source builds (the Makefile) update by rebuilding.
if [[ ( "$GOOS" == "windows" || "$GOOS" == "linux" ) && -z "$NO_UPDATER" ]]; then
    FILE=$([[ "$GOOS" == "windows" ]] && echo "updater-windows-x${GOARCH: -2}.exe" || echo "updater-linux-$GOARCH")
    curl -fLso "$DEST/updater$([[ "$GOOS" == "windows" ]] && echo ".exe")" "https://github.com/ppouria/updater/releases/latest/download/$FILE"
    [[ "$GOOS" == "linux" ]] && chmod +x "$DEST/updater"
fi

# The Slipstream client is a Rust program, so it ships beside the core, from its author's release and only with this checksum.
# NO_UPDATER: source builds leave it out, and RebConnect downloads it on first use. The same pins are in slipstream.cpp.
if [[ -z "$NO_UPDATER" ]]; then
    case "$GOOS-$GOARCH" in
      windows-amd64) SLIP=windows-x86_64.zip SLIP_SHA=7efc45bafab08aebacba10aa19562793de29dcd67e89f75ce8a3942b8da1e59e ;;
      windows-arm64) SLIP=windows-arm64.zip SLIP_SHA=bfb36b6cf7b87601906e0c6e2c26429cbb10a9b0b7b4bf21caa3531a8ad17235 ;;
      linux-amd64) SLIP=linux-x86_64.tar.gz SLIP_SHA=5572d407d685a4a87e4de5a7121566d48ac719068e50ad69705793dc6d9ff682 ;;
      linux-arm64) SLIP=linux-arm64.tar.gz SLIP_SHA=4220db98c49617c8453514afe6ea7455ccc6f31aad14f206643e9d81cd9b7e31 ;;
      darwin-amd64) SLIP=macos-x86_64.tar.gz SLIP_SHA=6e348795a8afbdec141b56c3126cecdedc16c7d88d2894c09d9c2488570276ad ;;
      darwin-arm64) SLIP=macos-arm64.tar.gz SLIP_SHA=ca48e23090575d4170dea79a077f2c9680d91de9cf5d57e5a666e5d658c1466d ;;
      *) SLIP= ;;
    esac
    if [[ -n "$SLIP" ]]; then
        SLIP_DIR=$(mktemp -d)
        curl -fLso "$SLIP_DIR/$SLIP" "https://github.com/Mygod/slipstream-rust/releases/download/v0.1.1/slipstream-$SLIP"
        echo "$SLIP_SHA  $SLIP_DIR/$SLIP" | shasum -a 256 -c -
        if [[ "$SLIP" == *.zip ]]; then
            unzip -q "$SLIP_DIR/$SLIP" -d "$SLIP_DIR"
        else
            tar -xzf "$SLIP_DIR/$SLIP" -C "$SLIP_DIR"
        fi
        SLIP_BIN=slipstream-client$([[ "$GOOS" == "windows" ]] && echo ".exe" || true)
        install -m 755 "$(find "$SLIP_DIR" -type f -name "$SLIP_BIN")" "$DEST/$SLIP_BIN"
        rm -rf "$SLIP_DIR"
    fi
fi

case "$GOOS" in
  windows)
    export CGO_ENABLED=0
    # cronet-go has no windows/386 library
    if [[ "$GOARCH" != "386" ]]; then
      TAGS+=",with_purego,with_naive_outbound"
    fi
    ;;
  darwin)
    TAGS+=",with_naive_outbound"
    export CGO_ENABLED=1 CGO_LDFLAGS="-weak_framework UniformTypeIdentifiers"
    # cgo otherwise builds for the runner's SDK and hard-links every API newer than the app's floor
    export MACOSX_DEPLOYMENT_TARGET=11.0
    ;;
  linux)
    TAGS+=",with_naive_outbound"
    # CRONET_PUREGO (the Makefile) loads libcronet.so at run time: linking libcronet.a needs lld 19 or newer for its CREL relocations.
    if [[ -n "$CRONET_PUREGO" ]]; then
      TAGS+=",with_purego"
    fi
    export CGO_ENABLED=1
    ;;
esac

#### Go: core ####
pushd core
pushd gen
protoc -I . --go_out=. --go-grpc_out=. libcore.proto
popd
if [[ "$GOOS" == "windows" ]]; then
  # sing-tun loads this only from beside the core, and only the very build it carries.
  go mod download github.com/sagernet/sing-tun
  install -m 644 "$(go list -m -f '{{.Dir}}' github.com/sagernet/sing-tun)/internal/wintun/${GOARCH/#386/x86}/wintun.dll" "$DEST/"
fi
if [[ "$GOOS" == "windows" && "$TAGS" == *with_naive_outbound* ]]; then
  # The lib module ships the DLL, so it is always the binding's generation.
  CRONET_LIB=github.com/sagernet/cronet-go/lib/windows_$GOARCH
  go mod download $CRONET_LIB
  install -m 644 "$(go list -m -f '{{.Dir}}' $CRONET_LIB)/libcronet.dll" "$DEST/"
fi
if [[ "$GOOS" == "linux" && -n "$CRONET_PUREGO" ]]; then
  CRONET_LIB=github.com/sagernet/cronet-go/lib/linux_$GOARCH
  go mod download $CRONET_LIB
  install -m 644 "$(go list -m -f '{{.Dir}}' $CRONET_LIB)/libcronet.so" "$DEST/"
fi
if [[ "$GOOS" == "darwin" ]]; then
  # cgo cannot detect a binding/lib ABI skew, so compare the headers the darwin lib was built against.
  CRONET_LIB=github.com/sagernet/cronet-go/lib/darwin_$GOARCH
  go mod download github.com/sagernet/cronet-go $CRONET_LIB
  CRONET_LIB_INCLUDE="$(go list -m -f '{{.Dir}}' $CRONET_LIB)/include"
  for header in "$(go list -m -f '{{.Dir}}' github.com/sagernet/cronet-go)"/include/*.h; do
    cmp -s "$header" "$CRONET_LIB_INCLUDE/${header##*/}" || { echo "cronet-go binding and $CRONET_LIB differ in ${header##*/}" >&2; exit 1; }
  done
fi
go build -v -o "$DEST" -trimpath -ldflags "$CORE_LDFLAGS" -tags "$TAGS"
popd
