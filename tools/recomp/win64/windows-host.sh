# Sourced by build-win64.sh, build-dxvk.sh and build-ffmpeg.sh after they set $root.
# On a Windows host (Git Bash / MSYS) the native tools get Windows paths (E:/...), so $root switches to that
# form; PATH entries stay POSIX (/e/...: a drive colon would split PATH). The toolchain is local, in build/deps
# (tools/recomp/win64/setup-windows-host.sh fetches it). On Linux this file changes nothing.
PYTHON=${PYTHON:-python3}
case $(uname -s) in
    MINGW*|MSYS*|CYGWIN*)
        root=$(cd "$root" && pwd -W)
        _deps=$(cygpath -u "$root/build/deps")
        MINGW=${MINGW:-$_deps/llvm-mingw-20260826-ucrt-x86_64}
        export PATH=$_deps/pyvenv/Scripts:$_deps/glslang-16.7.0/bin:$PATH
        PYTHON=python   # python3 is the Microsoft Store alias here
        unset _deps ;;
esac
