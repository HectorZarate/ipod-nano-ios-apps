# shellcheck shell=bash
# Shared link step for plain-C iPhone OS 3.1 apps built without the
# iOS SDK's libraries. Source this file, then call:
#   ios3_link <work dir> <output executable> <object files...>
# It links against generated stub dylibs that only carry the symbol names the
# objects import; the real libraries on the device are used at run time.
# Needs $REPO (the iOSOniPodNano checkout). IOS3_ARCH: armv6 (default) or armv7;
# the stubs match it, and the system's own armv6 libraries are used either way.

ios3_link() {
    local out="$1" exe="$2"
    shift 2
    local objs=("$@")
    : "${IOS3_ARCH:=armv6}"
    local stubs="$out/stubs" ld="$REPO/n31/tools/ld_wrapper.sh"
    mkdir -p "$stubs"

    nm -u "${objs[@]}" | grep -v ':$' | awk 'NF{print $NF}' | sort -u > "$out/undefined.txt"
    nm -gU "${objs[@]}" | awk 'NF==3{print $3}' | sort -u > "$out/defined.txt"
    comm -23 "$out/undefined.txt" "$out/defined.txt" > "$out/imports.txt"

    # make_stub <file> <install name> <symbols...>
    make_stub() {
        local name="$1" install="$2" id="$2" s
        shift 2
        {
            printf '.text\n.code 32\n.align 2\n'
            for s in "$@"; do
                case "$s" in
                    ___stderrp|___stdoutp|___stdinp) ;;
                    *) printf '.globl %s\n%s:\n  bx lr\n' "$s" "$s" ;;
                esac
            done
            printf '.data\n.align 2\n'
            for s in "$@"; do
                case "$s" in
                    ___stderrp|___stdoutp|___stdinp) printf '.globl %s\n%s:\n  .long 0\n' "$s" "$s" ;;
                esac
            done
        } > "$stubs/$name.s"
        clang -target "$IOS3_ARCH-apple-ios3.1" -isysroot "$(xcrun --show-sdk-path)" -Wno-incompatible-sysroot \
            -c "$stubs/$name.s" -o "$stubs/$name.o"
        local extra=()
        if [ "$name" = libSystem.B.dylib ]; then
            # Same trick as n31/sdk/build_stubs.sh: ld64 only allows this install
            # name to link without libSystem, so it is renamed afterwards.
            id=/usr/lib/system/libsystem_kernel.dylib
        else
            extra=("$stubs/libSystem.B.dylib")
        fi
        "$ld" -arch "$IOS3_ARCH" -dylib -iphoneos_version_min 3.1 -install_name "$id" \
            "$stubs/$name.o" ${extra[@]+"${extra[@]}"} -o "$stubs/$name"
        if [ "$id" != "$install" ]; then
            install_name_tool -id "$install" "$stubs/$name"
        fi
    }

    local objc_re='^_(objc_|sel_|class_)' cg_re='^_CG' uikit_re='^_UIApplicationMain$'
    # On iPhone OS 3 the compiler's integer division and 64-bit float
    # conversion helpers (and __clear_cache) live in libgcc_s, not libSystem
    local gcc_re='^___(u?(div|mod)[sd]i3|fix(uns)?[sd]fdi|float(un)?di[sd]f|clear_cache)$'
    # Symbol names never contain whitespace, so word splitting the grep output is safe.
    # shellcheck disable=SC2046
    make_stub libSystem.B.dylib /usr/lib/libSystem.B.dylib dyld_stub_binder \
        $(grep -vE "$objc_re|$cg_re|$uikit_re|$gcc_re|^dyld_stub_binder$" "$out/imports.txt")
    # shellcheck disable=SC2046
    make_stub libgcc_s.1.dylib /usr/lib/libgcc_s.1.dylib $(grep -E "$gcc_re" "$out/imports.txt")
    # shellcheck disable=SC2046
    make_stub libobjc.A.dylib /usr/lib/libobjc.A.dylib $(grep -E "$objc_re" "$out/imports.txt")
    # shellcheck disable=SC2046
    make_stub CoreGraphics /System/Library/Frameworks/CoreGraphics.framework/CoreGraphics \
        $(grep -E "$cg_re" "$out/imports.txt")
    make_stub UIKit /System/Library/Frameworks/UIKit.framework/UIKit _UIApplicationMain

    "$ld" -arch "$IOS3_ARCH" -iphoneos_version_min 3.1 -e __start "${objs[@]}" \
        "$stubs/libSystem.B.dylib" "$stubs/libgcc_s.1.dylib" "$stubs/libobjc.A.dylib" \
        "$stubs/CoreGraphics" "$stubs/UIKit" \
        -o "$exe"
}
