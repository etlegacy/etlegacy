#!/usr/bin/env bash
# encoding: utf-8
# shellcheck disable=SC2153,SC2181,SC2218,SC1091

# Made by the ET: Legacy team!
# script checks for needed applications
# and builds ET: Legacy

# Mandatory variables
_SRC=$(dirname -- "$(readlink -f -- "$0")")
BUILDDIR="${BUILD_DIR:-${_SRC}/build}"
SOURCEDIR="${_SRC}/src"
PROJECTDIR="${_SRC}/project"

if [[ "$(uname -s)" == "Darwin" ]]; then
    MODMAIN="${HOME}/Library/Application Support/etlegacy/etmain"
elif [ -d "${HOME}/.etlegacy" ]; then
    # legacy home path, still preferred by the engine when it exists
    MODMAIN="${HOME}/.etlegacy/etmain"
else
    # XDG base directory specification, a relative XDG_DATA_HOME is invalid
    case "${XDG_DATA_HOME}" in
        /*) MODMAIN="${XDG_DATA_HOME}/etlegacy/etmain" ;;
        *) MODMAIN="${HOME}/.local/share/etlegacy/etmain" ;;
    esac
fi

ETLEGACY_MIRROR="https://mirror.etlegacy.com/etmain/"

# if we are in a github-action environment, we don't want to use git to control workspace (use actions instead)
if [[ "${CI}" == "true" ]]; then
    allow_git=false
else
    allow_git=true
fi

# The same version CMake uses (cmake/ETLVersion.cmake) for the package names
if [[ -z "${CI_ETL_DESCRIBE}" ]]; then
    ETLEGACY_VERSION=$(git describe --abbrev=7 2>/dev/null)
else
    ETLEGACY_VERSION="${CI_ETL_DESCRIBE}"
fi

if [[ -z "${CI_ETL_TAG}" ]]; then
    ETLEGACY_SHORT_VERSION=$(git describe --abbrev=0 2>/dev/null)
else
    ETLEGACY_SHORT_VERSION="${CI_ETL_TAG}"
fi

echo "ET: Legacy version: ${ETLEGACY_VERSION}"

INSTALL_PREFIX=${HOME}/etlegacy

# By default everything is installed in a single relocatable directory, which is also
# what the release packages are made of. On Linux --fhs selects the FHS layout instead,
# with the per-user XDG prefix (~/.local) as default prefix:
#   <prefix>/bin, <prefix>/lib/etlegacy, <prefix>/share
portable_install=true
PREFIX_FROM_USER=

# Set this to false to disable colors
color=true

# Do 32bit build
x86_build=true

# Generate a compilation database for LSP usage
generate_compilation_database=false

# silent mode
silent_mode=false

# cmake toolchain file
TOOLCHAIN_FILE=${TOOLCHAIN_FILE:-}

cmake_args=()

# Command that can be run
# first array has the cmd names which can be given
# second array holds the functions which match the cmd names
easy_keys=(clean build generate package install uninstall download crust release project updatelicense watch _watch help)
easy_cmd=(run_clean run_build run_generate run_package run_install run_uninstall run_download run_uncrustify run_release run_project run_license_year_udpate run_watch run_watch_progress print_help)
easy_count=$((${#easy_keys[*]} - 1))

check_exit() {
    EXIT_CODE=$?
    if [ "$#" -ne 0 ]; then
        eval "$1"
        EXIT_CODE=$?
    fi
    if [ $EXIT_CODE != 0 ]; then
        echo Exiting!
        exit $EXIT_CODE
    fi
}

run_git() {
    if $allow_git; then
        git "${@:1}"
    else
        echo "Git usage is not allowed in this environment"
    fi
}

if $color; then
    # For color codes, see e.g. http://www.cplusplus.com/forum/unices/36461/
    boldgreen='\033[1;32m'
    boldlightblue='\033[1;36m'
    boldwhite='\033[1;37m'
    boldyellow='\033[1;33m'
    boldred='\033[1;31m'
    darkgreen='\033[0;32m'
    reset='\033[0m'
else
    boldgreen=
    boldlightblue=
    boldwhite=
    boldyellow=
    boldred=
    darkgreen=
    reset=
fi

einfo() {
    if $silent_mode; then
        return 1
    fi
    command echo -e "\n$boldgreen~~>$reset $boldwhite${1}$reset"
}

ewarning() {
    if $silent_mode; then
        return 1
    fi
    command echo -e "\n$boldred WARNING$boldyellow~~> $boldwhite${1}$reset"
}

ehead() {
    if $silent_mode; then
        return 1
    fi
    command echo -e "$boldlightblue * $boldwhite${1}$reset"
}

echo() {
    if $silent_mode; then
        return 1
    fi
    command echo -e "${1}"
}

app_exists() { command -v "$1" &>/dev/null; }

checkapp() {
    if [ "${2}" ]; then
        ISPROBLEM=${2}
    else
        ISPROBLEM=1
    fi

    if app_exists "$1"; then
        printf "  %-10s $boldgreen%s$reset: %s\n" "${1}" "found" "${BINPATH}"
    else
        if [ "${ISPROBLEM}" == 0 ]; then
            printf "  %-10s $boldyellow%s$reset\n" "${1}" "not found but no problem"
        else
            printf "  %-10s $boldred%s$reset\n" "${1}" "not found"
        fi
    fi
}

_detectlinuxdistro() {
    # check for most popular distro files
    _DISTROFILES="
		/etc/gentoo-release /etc/slackware-release
		/etc/debian_version /etc/debian_release /etc/ubuntu-release
		/etc/redhat-release /etc/centos-release /etc/fedora-release
		/etc/SuSE-release /etc/novell-release /etc/sles-release"

    for distro in ${_DISTROFILES}; do
        [ -e "${distro}" ] && echo "$(<"${distro}")" && exit
    done

    # archlinux has empty file...
    [ -e "/etc/arch-release" ] && echo "Arch Linux" && exit

    # Alpine Linux only has a version number
    [ -e "/etc/alpine-release" ] && echo "Alpine Linux $(</etc/alpine-release)" && exit

    # oh, maybe we have /etc/lsb-release?
    if [ -e "/etc/lsb-release" ]; then
        . "/etc/lsb-release"
        [ ! "${DISTRIB_DESCRIPTION}" ] && DISTRIB_DESCRIPTION="${DISTRIB_ID} ${DISTRIB_RELEASE}"
        echo "${DISTRIB_DESCRIPTION}"
        exit
    fi
    echo "Unknown Linux"
}

detectos() {
    PLATFORMSYS=$(uname -s)
    PLATFORMARCH=$(uname -m)
    # PLATFORMARCHBASE=`uname -p`
    PLATFORM_IS_DARWIN=0

    if [[ ${PLATFORMSYS} == "Linux" ]]; then
        DISTRO=$(_detectlinuxdistro)
    elif [[ ${PLATFORMSYS} == "Darwin" ]]; then
        PLATFORMSYS=$(sw_vers -productName)
        DISTRO=$(sw_vers -productVersion)
        PLATFORM_IS_DARWIN=1

        # Check if x86_build is set and an osx vesion as of Catalina or higher is used
        IFS='.' read -r -a ver <<<"$DISTRO"
        if { [ "${ver[0]}" -gt 10 ] || [ "${ver[1]}" -gt 13 ]; } && [ "${x86_build}" = true ]; then
            einfo "You can't compile 32bit binaries with Mac OS ${ver[0]}.${ver[1]}. Use the flag \"-64\". Aborting."
            exit 1
        fi
    else
        DISTRO="Unknown"
    fi

    command echo -e "  running on: $boldgreen${PLATFORMSYS}$reset $darkgreen${PLATFORMARCH}$reset - $boldlightblue${DISTRO}$reset"
}

# This is in reference to https://cmake.org/pipermail/cmake/2016-April/063312.html
# Long story short, setting the cross compile state in cmake does not work on all platforms
# so lets set the -m32 flag before we run cmake
set_compiler() {
    if [ "${3}" == true ]; then
        export CC="${1} -m32"
        export CXX="${2} -m32"
    else
        export CC=${1}
        export CXX=${2}
    fi
}

check_compiler() {
    if [ -z "$CC" ] && [ -z "$CXX" ]; then
        app_exists "gcc" && GCCFOUND=1
        app_exists "g++" && GPLUSFOUND=1
        app_exists "clang" && CLANGFOUND=1
        app_exists "clang++" && CLANGPLUSFOUND=1
        if [ "$GCCFOUND" ] && [ "$GPLUSFOUND" ]; then
            set_compiler gcc g++ $x86_build
        elif [ "$CLANGFOUND" ] && [ "$CLANGPLUSFOUND" ]; then
            set_compiler clang clang++ $x86_build
        else
            einfo "Missing compiler. Exiting."
            exit 1
        fi
    fi
}

print_startup() {
    echo
    ehead "ET: Legacy Easy Builder"
    ehead "==============================="
    ehead "This script will check for binaries needed to compile ET: Legacy"
    ehead "Then it will build ET: Legacy into ${BUILDDIR}/ directory"
    echo

    einfo "Checking for needed apps to compile..."

    echo
    detectos
    echo
    checkapp autoconf
    checkapp libtoolize
    checkapp cmake
    checkapp gcc
    checkapp g++
    checkapp clang 0
    checkapp clang++ 0
    checkapp git 0
    checkapp zip
    checkapp nasm
    checkapp entr 0
    echo

    check_compiler

    einfo "Using compilers:"

    echo
    echo "  CC  = ${CC}"
    echo "  CXX = ${CXX}"
}

setup_sensible_defaults() {
    # Default to 64 bit builds on OSX
    if [[ $(uname -s) == "Darwin" ]]; then
        CROSS_COMPILE32=0
        x86_build=false

        # Detect Apple Silicon (arm64) and set architecture accordingly
        if [[ $(uname -m) == "arm64" ]]; then
            # Default to arm64 unless user overrides with --osx-arc
            MACOS_ARCHITECTURES=${MACOS_ARCHITECTURES:-arm64}
            einfo "Detected Apple Silicon (arm64). Defaulting to arm64 build."
        else
            # Default to x86_64 unless user overrides
            MACOS_ARCHITECTURES=${MACOS_ARCHITECTURES:-x86_64}
            einfo "Detected Intel Mac (x86_64). Defaulting to x86_64 build."
        fi
    fi
}

parse_commandline() {
    for var in "$@"; do
        if [ "$var" = "--silent" ]; then
            silent_mode=true
        elif [[ $var == --build=* ]]; then
            BUILDDIR=$(echo "$var" | cut -d'=' -f 2)
            einfo "Will use build dir of: ${BUILDDIR}"
        elif [ "$var" = "--fhs" ]; then
            portable_install=false
        elif [[ $var == --prefix=* ]]; then
            PREFIX_FROM_USER=1
            INSTALL_PREFIX=$(echo "$var" | cut -d'=' -f 2)
            einfo "Will use installation dir of: ${INSTALL_PREFIX}"
        elif [[ $var == --osx=* ]]; then
            MACOS_DEPLOYMENT_TARGET=$(echo "$var" | cut -d'=' -f 2)
            einfo "Will use OSX target version: ${MACOS_DEPLOYMENT_TARGET}"
        elif [[ $var == --osx-arc=* ]]; then
            MACOS_ARCHITECTURES=$(echo "$var" | cut -d'=' -f 2)
            einfo "Will target OSX architecture(s): ${MACOS_ARCHITECTURES}"
        elif [[ $var == --sysroot=* ]]; then
            XCODE_SDK_PATH=$(echo "$var" | cut -d'=' -f 2)
            einfo "Will use OSX sysroot: ${XCODE_SDK_PATH}"
        elif [[ $var == --toolchain=* ]]; then
            TOOLCHAIN_FILE=$(echo "$var" | cut -d'=' -f 2)
            einfo "Will use toolchain file: ${TOOLCHAIN_FILE}"
        elif [ "$var" = "-64" ]; then
            einfo "Will disable crosscompile"
            CROSS_COMPILE32=0
            x86_build=false
        elif [ "$var" = "-32" ]; then
            einfo "Will enable crosscompile"
            CROSS_COMPILE32=1
            x86_build=true
        elif [ "$var" = "-nossl" ] || [ "$var" = "-no-ssl" ]; then
            einfo "Will disable SSL"
            FEATURE_SSL=0
            BUNDLED_OPENSSL=0
            BUNDLED_WOLFSSL=0
            FEATURE_AUTH=0
        elif [ "$var" = "-noauth" ] || [ "$var" = "-no-auth" ]; then
            einfo "Will disable authentication"
            FEATURE_AUTH=0
        elif [ "$var" = "-zip" ]; then
            ZIP_ONLY=1
        elif [ "$var" = "-clang" ]; then
            einfo "Will use clang"
            set_compiler clang clang++ $x86_build
        elif [ "$var" = "-lsp" ]; then
            setup_lsp
        elif [ "$var" = "-gcc" ]; then
            einfo "Will use gcc"
            set_compiler gcc g++ $x86_build
        elif [ "$var" = "-debug" ]; then
            einfo "Will enable debug build"
            RELEASE_TYPE="Debug"
        elif [ "$var" = "-nodb" ] || [ "$var" = "-no-db" ]; then
            einfo "Will disable database"
            FEATURE_DBMS=0
            BUNDLED_SQLITE3=0
        elif [ "$var" = "-vk" ] || [ "$var" = "-vulkan" ]; then
            einfo "Will enable Vulkan renderer"
            FEATURE_RENDERER_VULKAN=1
        elif [ "$var" = "-nor1" ] || [ "$var" = "-no-r1" ]; then
            einfo "Will disable OpenGL1 renderer"
            FEATURE_RENDERER1=0
        elif [ "$var" = "-nor2" ] || [ "$var" = "-no-r2" ]; then
            einfo "Will disable renderer2"
            FEATURE_RENDERER2=0
        elif [ "$var" = "-nodynamic" ] || [ "$var" = "-no-dynamic" ]; then
            einfo "Will disable dynamic renderer build"
            RENDERER_DYNAMIC=0
        elif [ "$var" = "-jpeg-turbo" ]; then
            einfo "Will enable system jpeg turbo"
            BUNDLED_JPEG=0
        elif [ "$var" = "-systemlib" ] || [ "$var" = "-systemlibs" ]; then
            einfo "Will disable bundled libraries"
            BUNDLED_LIBS=0
            BUNDLED_SDL=0
            BUNDLED_ZLIB=0
            BUNDLED_MINIZIP=0
            BUNDLED_CURL=0
            BUNDLED_JPEG=0
            BUNDLED_LUA=0
            BUNDLED_OGG_VORBIS=0
            BUNDLED_THEORA=0
            BUNDLED_OPENAL=0
            BUNDLED_GLEW=0
            BUNDLED_FREETYPE=0
            BUNDLED_PNG=0
            BUNDLED_SQLITE3=0
            BUNDLED_OPENSSL=0
            BUNDLED_WOLFSSL=0
        elif [ "$var" = "-noextra" ] || [ "$var" = "-no-extra" ]; then
            einfo "Will disable installation of Omni-bot, GeoIP and WolfAdmin"
            INSTALL_EXTRA=0
            INSTALL_OMNIBOT=0
            INSTALL_GEOIP=0
            INSTALL_WOLFADMIN=0
        elif [ "$var" = "-noupdate" ] || [ "$var" = "-no-update" ]; then
            einfo "Will disable autoupdate"
            FEATURE_AUTOUPDATE=0
        elif [ "$var" = "-RPI" ] || [ "$var" = "-RPIT" ]; then
            einfo "Will enable Raspberry PI build ..."
            # If we are using RPIT (T for the toolchain) then we will use the default toolchain file
            if [ "$var" = "-RPIT" ]; then
                if [ -n "$TOOLCHAIN_FILE" ]; then
                    einfo "Will use toolchain file: ${TOOLCHAIN_FILE}"
                else
                    einfo "Will use default RPI toolchain file"
                    TOOLCHAIN_FILE=${_SRC}/cmake/Toolchain-cross-aarch64-linux.cmake
                fi
            fi
            CROSS_COMPILE32=0
            x86_build=false
            FEATURE_RENDERER_GLES=0
            RENDERER_DYNAMIC=0
            FEATURE_RENDERER2=0
            FEATURE_OGG_VORBIS=1
            FEATURE_THEORA=1
            BUNDLED_GLEW=1
            FEATURE_FREETYPE=1
            FEATURE_LUASQL=1
            FEATURE_PNG=1
            FEATURE_OMNIBOT=1
            INSTALL_OMNIBOT=1
        elif [ "$var" = "-ninja" ]; then
            einfo "Will use Ninja instead of Unix Makefile"
            MAKEFILE_GENERATOR=${MAKEFILE_GENERATOR:-Ninja}
        elif [ "$var" = "-nopk3" ]; then
            einfo "Will disable building mod pk3 file"
            BUILD_MOD_PK3=0
        elif [ "$var" = "-mod" ]; then
            einfo "Will only build the mod"
            BUILD_CLIENT=0
            BUILD_SERVER=0
            FEATURE_RENDERER2=0
            FEATURE_RENDERER_GLES=0
            RENDERER_DYNAMIC=0

            FEATURE_CURL=0
            FEATURE_OGG_VORBIS=0
            FEATURE_THEORA=0
            FEATURE_OPENAL=0
            FEATURE_FREETYPE=0
            FEATURE_PNG=0

            BUNDLED_SDL=0
            BUNDLED_ZLIB=0
            BUNDLED_MINIZIP=0
            BUNDLED_JPEG=0
            BUNDLED_OGG_VORBIS=0
            BUNDLED_THEORA=0
            BUNDLED_GLEW=0
            BUNDLED_FREETYPE=0
            BUNDLED_PNG=0
            BUNDLED_CURL=0
            BUNDLED_OPENAL=0
        elif [ "$var" = "-server" ]; then
            einfo "Will only build server requirements"
            BUILD_CLIENT=0
            BUILD_SERVER=1
            FEATURE_RENDERER2=0
            FEATURE_RENDERER_GLES=0
            RENDERER_DYNAMIC=0

            FEATURE_OGG_VORBIS=0
            FEATURE_THEORA=0
            FEATURE_OPENAL=0
            FEATURE_FREETYPE=0
            FEATURE_PNG=0

            BUNDLED_SDL=0
            BUNDLED_ZLIB=1
            BUNDLED_MINIZIP=1
            BUNDLED_JPEG=0
            BUNDLED_OGG_VORBIS=0
            BUNDLED_THEORA=0
            BUNDLED_GLEW=0
            BUNDLED_FREETYPE=0
            BUNDLED_PNG=0
            BUNDLED_OPENAL=0
        elif [ "$var" = "-etpub" ]; then
            MODNAME="etpub"
            MODURL="https://etpub.org"
        elif [ "$var" = "-jaymod" ]; then
            MODNAME="jaymod"
            MODURL="https://jaymod.clanfu.org"
        elif [ "$var" = "-nq" ]; then
            MODNAME="nq"
            MODURL="http://www.shitstorm.org"
        else
            # drop the script commands from the result
            for index in ${!easy_keys[*]}; do
                #printf "%4d: %s\n" $index ${easy_keys[$index]}
                if [ "$easy_count" = "$index" ] && [ ! "$var" = "${easy_keys[$index]}" ]; then
                    if [ -z "$PARSE_CMD" ]; then
                        PARSE_CMD=$var
                    else
                        PARSE_CMD="$PARSE_CMD $var"
                    fi
                elif [[ "$var" = "${easy_keys[$index]}" ]]; then
                    break
                fi
            done
        fi
    done
}

generate_configuration() {
    # Generator wich to use with CMake on the generate step
    MAKEFILE_GENERATOR=${MAKEFILE_GENERATOR:-Unix Makefiles}

    #cmake variables
    RELEASE_TYPE=${RELEASE_TYPE:-Release}
    CROSS_COMPILE32=${CROSS_COMPILE32:-1}
    BUILD_SERVER=${BUILD_SERVER:-1}
    BUILD_CLIENT=${BUILD_CLIENT:-1}
    BUILD_MOD=${BUILD_MOD:-1}
    BUILD_MOD_PK3=${BUILD_MOD_PK3:-1}
    BUILD_PAK_PK3=${BUILD_PAK_PK3:-1}
    ZIP_ONLY=${ZIP_ONLY:-0}
    BUNDLED_LIBS=${BUNDLED_LIBS:-1}
    BUNDLED_SDL=${BUNDLED_SDL:-1}
    BUNDLED_ZLIB=${BUNDLED_ZLIB:-1}
    BUNDLED_MINIZIP=${BUNDLED_MINIZIP:-1}
    BUNDLED_JPEG=${BUNDLED_JPEG:-1}
    BUNDLED_LUA=${BUNDLED_LUA:-1}
    BUNDLED_OGG_VORBIS=${BUNDLED_OGG_VORBIS:-1}
    BUNDLED_THEORA=${BUNDLED_THEORA:-1}
    BUNDLED_GLEW=${BUNDLED_GLEW:-1}
    BUNDLED_FREETYPE=${BUNDLED_FREETYPE:-1}
    BUNDLED_PNG=${BUNDLED_PNG:-1}
    BUNDLED_SQLITE3=${BUNDLED_SQLITE3:-1}

    FEATURE_CURL=${FEATURE_CURL:-1}
    FEATURE_SSL=${FEATURE_SSL:-1}
    FEATURE_AUTH=${FEATURE_AUTH:-1}

    if [ "$PLATFORM_IS_DARWIN" -ne 1 ]; then
        BUNDLED_CURL=${BUNDLED_CURL:-1}
        BUNDLED_OPENSSL=${BUNDLED_OPENSSL:-1}
        BUNDLED_WOLFSSL=${BUNDLED_WOLFSSL:-0}
        BUNDLED_OPENAL=${BUNDLED_OPENAL:-1}
    else
        # If we are using the authentication system, default to the bundled curl for now (see bellow)
        # On macos the system curl cause the request to fail when swapping get and post requests sometimes
        # TODO: recheck the curl failure on macos after a system upgrade later 20204
        if [ "$FEATURE_AUTH" -eq 1 ]; then
            einfo "Authentication is enabled, defaulting to bundled curl"
            BUNDLED_CURL=${BUNDLED_CURL:-1}
        else
            BUNDLED_CURL=${BUNDLED_CURL:-0}
        fi
        BUNDLED_OPENSSL=${BUNDLED_OPENSSL:-0}
        BUNDLED_WOLFSSL=${BUNDLED_WOLFSSL:-0}
        BUNDLED_OPENAL=${BUNDLED_OPENAL:-0}
        CMAKE_OSX_DEPLOYMENT_TARGET=${MACOS_DEPLOYMENT_TARGET:-11.0} # Use 11.0 for Apple Silicon compatibility
    fi

    FEATURE_RENDERER1=${FEATURE_RENDERER1:-1}
    FEATURE_RENDERER2=${FEATURE_RENDERER2:-0}
    FEATURE_RENDERER_GLES=${FEATURE_RENDERER_GLES:-0}
    FEATURE_RENDERER_VULKAN=${FEATURE_RENDERER_VULKAN:-0}
    RENDERER_DYNAMIC=${RENDERER_DYNAMIC:-1}

    # a static build holds only one renderer (e.g. -RPIT, -nodynamic)
    if [ "$FEATURE_RENDERER_VULKAN" -eq 1 ] && [ "$FEATURE_RENDERER1" -eq 1 ] && [ "$RENDERER_DYNAMIC" -eq 0 ]; then
        einfo "Vulkan and OpenGL1 renderers: building them as dynamic libraries"
        RENDERER_DYNAMIC=1
    fi

    if [ "$FEATURE_SSL" -eq 0 ] && [ "$FEATURE_AUTH" -eq 1 ]; then
        ewarning "SSL is disabled, but authentication is enabled. Disabling authentication."
        FEATURE_AUTH=0
    fi

    FEATURE_OGG_VORBIS=${FEATURE_OGG_VORBIS:-1}
    FEATURE_THEORA=${FEATURE_THEORA:-1}
    FEATURE_OPENAL=${FEATURE_OPENAL:-1}
    FEATURE_FREETYPE=${FEATURE_FREETYPE:-1}
    FEATURE_PNG=${FEATURE_PNG:-1}
    FEATURE_TRACKER=${FEATURE_TRACKER:-1}
    FEATURE_GETTEXT=${FEATURE_GETTEXT:-1}
    FEATURE_DBMS=${FEATURE_DBMS:-1}
    FEATURE_LUA=${FEATURE_LUA:-1}
    FEATURE_MULTIVIEW=${FEATURE_MULTIVIEW:-1}
    FEATURE_EDV=${FEATURE_EDV:-1}
    FEATURE_ANTICHEAT=${FEATURE_ANTICHEAT:-1}
    FEATURE_XPSAVE=${FEATURE_XPSAVE:-1}
    FEATURE_RATING=${FEATURE_RATING:-1}
    FEATURE_AUTOUPDATE=${FEATURE_AUTOUPDATE:-1}
    FEATURE_LUASQL=${FEATURE_LUASQL:-1}
    INSTALL_EXTRA=${INSTALL_EXTRA:-1}
    INSTALL_GEOIP=${INSTALL_GEOIP:-1}
    INSTALL_WOLFADMIN=${INSTALL_WOLFADMIN:-1}

    if [ "$PLATFORM_IS_DARWIN" -ne 1 ]; then
        FEATURE_OMNIBOT=${FEATURE_OMNIBOT:-1}
        INSTALL_OMNIBOT=${INSTALL_OMNIBOT:-1}
    else
        # No Omnibot Support for OSX, so dismiss it
        FEATURE_OMNIBOT=0
        INSTALL_OMNIBOT=0
    fi

    MODNAME=${MODNAME:-legacy}
    MODURL=${MODURL:-www.etlegacy.com}

    einfo "Configuring ET: Legacy..."
    cmake_args+=(
        "-DCMAKE_BUILD_TYPE=${RELEASE_TYPE}"
        "-DCROSS_COMPILE32=${CROSS_COMPILE32}"
        "-DZIP_ONLY=${ZIP_ONLY}"
        "-DBUILD_SERVER=${BUILD_SERVER}"
        "-DBUILD_CLIENT=${BUILD_CLIENT}"
        "-DBUILD_MOD=${BUILD_MOD}"
        "-DBUILD_MOD_PK3=${BUILD_MOD_PK3}"
        "-DBUNDLED_LIBS=${BUNDLED_LIBS}"
        "-DBUNDLED_SDL=${BUNDLED_SDL}"
        "-DBUNDLED_ZLIB=${BUNDLED_ZLIB}"
        "-DBUNDLED_MINIZIP=${BUNDLED_MINIZIP}"
        "-DBUNDLED_JPEG=${BUNDLED_JPEG}"
        "-DBUNDLED_CURL=${BUNDLED_CURL}"
        "-DBUNDLED_WOLFSSL=${BUNDLED_WOLFSSL}"
        "-DBUNDLED_OPENSSL=${BUNDLED_OPENSSL}"
        "-DBUNDLED_LUA=${BUNDLED_LUA}"
        "-DBUNDLED_OGG_VORBIS=${BUNDLED_OGG_VORBIS}"
        "-DBUNDLED_THEORA=${BUNDLED_THEORA}"
        "-DBUNDLED_OPENAL=${BUNDLED_OPENAL}"
        "-DBUNDLED_GLEW=${BUNDLED_GLEW}"
        "-DBUNDLED_FREETYPE=${BUNDLED_FREETYPE}"
        "-DBUNDLED_PNG=${BUNDLED_PNG}"
        "-DBUNDLED_SQLITE3=${BUNDLED_SQLITE3}"
        "-DBUNDLED_OPENSSL=${BUNDLED_OPENSSL}"
        "-DBUNDLED_WOLFSSL=${BUNDLED_WOLFSSL}"
        "-DFEATURE_CURL=${FEATURE_CURL}"
        "-DFEATURE_SSL=${FEATURE_SSL}"
        "-DFEATURE_AUTH=${FEATURE_AUTH}"
        "-DFEATURE_OGG_VORBIS=${FEATURE_OGG_VORBIS}"
        "-DFEATURE_THEORA=${FEATURE_THEORA}"
        "-DFEATURE_OPENAL=${FEATURE_OPENAL}"
        "-DFEATURE_FREETYPE=${FEATURE_FREETYPE}"
        "-DFEATURE_PNG=${FEATURE_PNG}"
        "-DFEATURE_TRACKER=${FEATURE_TRACKER}"
        "-DFEATURE_LUA=${FEATURE_LUA}"
        "-DFEATURE_MULTIVIEW=${FEATURE_MULTIVIEW}"
        "-DFEATURE_EDV=${FEATURE_EDV}"
        "-DFEATURE_ANTICHEAT=${FEATURE_ANTICHEAT}"
        "-DFEATURE_GETTEXT=${FEATURE_GETTEXT}"
        "-DFEATURE_DBMS=${FEATURE_DBMS}"
        "-DFEATURE_XPSAVE=${FEATURE_XPSAVE}"
        "-DFEATURE_RATING=${FEATURE_RATING}"
        "-DFEATURE_AUTOUPDATE=${FEATURE_AUTOUPDATE}"
        "-DFEATURE_RENDERER1=${FEATURE_RENDERER1}"
        "-DFEATURE_RENDERER2=${FEATURE_RENDERER2}"
        "-DFEATURE_RENDERER_GLES=${FEATURE_RENDERER_GLES}"
        "-DFEATURE_RENDERER_VULKAN=${FEATURE_RENDERER_VULKAN}"
        "-DRENDERER_DYNAMIC=${RENDERER_DYNAMIC}"
        "-DFEATURE_LUASQL=${FEATURE_LUASQL}"
        "-DFEATURE_OMNIBOT=${FEATURE_OMNIBOT}"
        "-DINSTALL_EXTRA=${INSTALL_EXTRA}"
        "-DINSTALL_OMNIBOT=${INSTALL_OMNIBOT}"
        "-DINSTALL_GEOIP=${INSTALL_GEOIP}"
        "-DINSTALL_WOLFADMIN=${INSTALL_WOLFADMIN}"
        "-DMODNAME=${MODNAME}"
        "-DMODURL=${MODURL}"
    )

    if [ -n "$TOOLCHAIN_FILE" ]; then
        cmake_args+=(
            "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}"
        )
    fi

    # precompiled Vulkan shaders instead of a GLSL compiler (the CI's vk-shaders job)
    if [ -n "$VK_SHADER_PREBUILT_DIR" ]; then
        local abs_shader_dir
        abs_shader_dir=$(realpath "$VK_SHADER_PREBUILT_DIR")
        cmake_args+=(
            "-DVK_SHADER_PREBUILT_DIR=${abs_shader_dir}"
        )
    fi

    if [ "${DEV}" != 1 ]; then
        if [ "${PLATFORMSYS}" == "Mac OS X" ] || [ "${PLATFORMSYS}" == "macOS" ]; then
            PREFIX=${INSTALL_PREFIX}
            cmake_args+=(
                "-DXCODE_SDK_PATH=${XCODE_SDK_PATH}"
                "-DCMAKE_INSTALL_PREFIX=${PREFIX}"
                "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
                "-DINSTALL_DEFAULT_MODDIR=./"
                "-DINSTALL_DEFAULT_SHAREDIR=./"
                "-DINSTALL_DEFAULT_BINDIR=./"
                "-DINSTALL_DEFAULT_BASEDIR=./"
            )
            if [ -n "$MACOS_ARCHITECTURES" ]; then
                cmake_args+=(
                    "-DCMAKE_OSX_ARCHITECTURES=${MACOS_ARCHITECTURES}"
                )
                einfo "Building for macOS architecture(s): ${MACOS_ARCHITECTURES}"
            fi

        elif $portable_install || [ "${PLATFORMSYS}" != "Linux" ]; then
            PREFIX=${INSTALL_PREFIX}
            cmake_args+=(
                "-DCMAKE_INSTALL_PREFIX=${PREFIX}"
                "-DINSTALL_DEFAULT_MODDIR=."
                "-DINSTALL_DEFAULT_SHAREDIR=."
                "-DINSTALL_DEFAULT_BINDIR=."
                "-DINSTALL_DEFAULT_BASEDIR=."
            )
        else
            PREFIX=${INSTALL_PREFIX}
            cmake_args+=(
                "-DCMAKE_INSTALL_PREFIX=${PREFIX}"
                "-DINSTALL_DEFAULT_BINDIR=bin"
                "-DINSTALL_DEFAULT_SHAREDIR=share"
                "-DINSTALL_DEFAULT_MODDIR=lib/etlegacy"
                "-DINSTALL_DEFAULT_BASEDIR=${PREFIX}/lib/etlegacy"
            )
        fi
    fi

    if $generate_compilation_database; then
        cmake_args+=(
            "-DCMAKE_EXPORT_COMPILE_COMMANDS=1"
        )
    fi

    if [ -n "$silent_mode" ]; then
        printf "%busing: %b\n" "$boldyellow" "$boldwhite"
        for cmake_arg in "${cmake_args[@]}"; do
            printf "   %s\n" "$cmake_arg"
        done
        printf "%b" "$reset"
    fi
}

setup_lsp() {
    einfo "Setting up clangd (for lsp)"
    generate_compilation_database=true
    cat >"${_SRC}"/.clangd <<EOT
CompileFlags:
  CompilationDatabase: "${BUILDDIR}"
EOT
}

# Check if the bundled libs repo has been loaded
handle_bundled_libs() {
    if [[ ! -e "${_SRC}/libs/CMakeLists.txt" ]]; then
        einfo "Getting bundled libs..."
        run_git submodule init
        run_git submodule update
    fi
}

run_clean() {
    einfo "Clean..."
    if [ -d "${BUILDDIR}" ]; then
        rm -rf "${BUILDDIR}"
    fi
    CLEANLIBS=1
    if [[ -e "${_SRC}/libs/CMakeLists.txt" && ${CLEANLIBS} ]]; then
        # this doesn't work?
        if [ "${BUNDLED_SDL}" == 1 ]; then
            einfo "Cleaning SDL..."
            cd "${_SRC}"/libs/sdl2
            make clean
        fi
        if [ "${BUNDLED_ZLIB}" == 1 ]; then
            einfo "Cleaning ZLib..."
            cd "${_SRC}"/libs/zlib
            make distclean
        fi
        if [ "${BUNDLED_MINIZIP}" == 1 ]; then
            einfo "Cleaning MiniZip..."
            cd "${_SRC}"/libs/minizip
            make clean
        fi
        if [ "${BUNDLED_JPEG}" == 1 ]; then
            einfo "Cleaning libjpeg-turbo..."
            cd "${_SRC}"/libs/jpegturbo
            make clean
        fi
        if [ "${BUNDLED_CURL}" == 1 ]; then
            einfo "Cleaning libcurl..."
            cd "${_SRC}"/libs/curl/src
            make clean
        fi
        if [ "${BUNDLED_LUA}" == 1 ]; then
            einfo "Cleaning Lua..."
            cd "${_SRC}"/libs/lua/src
            make clean
        fi
        if [ "${BUNDLED_OGG_VORBIS}" == 1 ]; then
            einfo "Cleaning libogg..."
            cd "${_SRC}"/libs/ogg
            make clean
            einfo "Cleaning libvorbis..."
            cd "${_SRC}"/libs/vorbis
            make clean
            # einfo "Cleaning libtheora..."
            # cd ${_SRC}/libs/theora; make clean
        fi
        if [ "${BUNDLED_OPENAL}" == 1 ]; then
            einfo "Cleaning openAL..."
            cd "${_SRC}"/libs/openal
            make clean
        fi
        if [ "${BUNDLED_PNG}" == 1 ]; then
            einfo "Cleaning libpng..."
            cd "${_SRC}"/libs/libpng
            make clean
        fi

        cd "${_SRC}"/libs
        run_git clean -d -f
    fi
}

run_generate() {
    einfo "Generating makefiles: ${MAKEFILE_GENERATOR}..."
    mkdir -p "${BUILDDIR}"
    cd "${BUILDDIR}"
    cmake -G "${MAKEFILE_GENERATOR}" "${cmake_args[@]}" ..
    check_exit
}

run_build() {
    run_generate
    einfo "Build..."
    if [ -z "$CMD_ARGS" ]; then
        cmake --build . --config "$RELEASE_TYPE"
    else
        # Pass the extra args to the build tool, what ever it might be
        cmake --build . --config "$RELEASE_TYPE" -- "${CMD_ARGS}"
    fi
    check_exit
}

set_osx_folder_icon_python() {
    # Needs to be the osx:s default python install!
    /usr/bin/python <<END
import Cocoa
import sys
import os
import glob
import shutil
iconfile = "icon.png"
foldername = "ETLegacy"
if os.path.isdir(foldername):
	shutil.rmtree(foldername)
files = [f for f in glob.glob('./_CPack_Packages/Darwin/TGZ/etlegacy*') if os.path.isdir(f)]
if len(files) == 1 :
	packfolder = files[0]
	shutil.copytree(packfolder, foldername)
	print 'Copied the mod install folder'
	Cocoa.NSWorkspace.sharedWorkspace().setIcon_forFile_options_(Cocoa.NSImage.alloc().initWithContentsOfFile_(iconfile), foldername, 0) or sys.exit("Unable to set file icon")
	print 'The icon succesfully set'
END
}

set_osx_folder_icon_tooled() {
    # Use MacOS developer tools
    # Set the image as its own icon
    sips -i icon.png
    # Export the icon data
    DeRez -only icns icon.png >tmpicons.rscs
    # make sure we are staring with a clean slate
    rm -Rf ./ETLegacy
    # Copy the CPack generate folder here
    cp -R ./_CPack_Packages/Darwin/TGZ/etlegacy*/ ./ETLegacy
    # Append the image data into a special icon file inside the folder
    Rez -append tmpicons.rscs -o $'ETLegacy/Icon\r'
    # Set the icon for the folder
    SetFile -a C ETLegacy
    # Hide the icon file
    SetFile -a V $'ETLegacy/Icon\r'
}

create_ready_osx_dmg() {
    # Builds the DMG installer with only the tools macOS ships
    python3 "${_SRC}/misc/macos/make-dmg.py" \
        --volname "ET Legacy ${dmg_version}" \
        --background osx-dmg-background.jpg --background-2x osx-dmg-background@2x.jpg \
        --icon "${_SRC}/misc/etl.icns" --window 640x400 \
        --item ETLegacy:192,250 --link /Applications:456,250 \
        "etlegacy-${ETLEGACY_VERSION}.dmg"
    check_exit
}

create_osx_dmg_plate() {
    # The plate under each icon name in the DMG window, as worn metal with
    # scratches: 86x18 points, drawn at twice the size (the grain and scratches
    # at 200x44, then scaled down). Finder draws the names
    # black in light mode and white in dark mode; the plate's average gray
    # #767676 gives both the same contrast, so the grain and wear stay centered
    # on it. The seeds and scratch lines are fixed, so every build looks alike.
    local w=172 h=36 r=8
    magick -size 200x44 xc:'#767676' \
        \( -size 200x44 xc:gray50 -seed 11 -attenuate 1 +noise Random -channel G -separate +channel \
        -blur 0x5 -auto-level -fx "(u-mean)*0.16+0.5" \) \
        -compose mathematics -define compose:args=0,1,1,-0.5 -composite -compose over \
        -seed 7 -attenuate 0.3 +noise Gaussian -colorspace gray \
        -fill none -strokewidth 1 \
        -stroke 'rgba(255,255,255,0.28)' -draw "line 14,9 46,13" -draw "line 121,29 158,24" -draw "line 150,10 183,8" -draw "line 60,35 71,33" \
        -stroke 'rgba(255,255,255,0.14)' -draw "line 40,17 97,22" -draw "line 101,7 112,12" -draw "line 165,30 190,35" -draw "line 6,30 15,27" \
        -stroke 'rgba(0,0,0,0.28)' -draw "line 30,33 61,28" -draw "line 133,14 151,18" -draw "line 178,33 191,25" \
        -stroke 'rgba(0,0,0,0.15)' -draw "line 8,21 18,29" -draw "line 82,26 125,31" -draw "line 104,36 112,34" -draw "line 52,6 79,8" \
        -resize ${w}x${h}\! \
        -stroke 'rgba(255,255,255,0.35)' -draw "line $r,1 $((w - r)),1" \
        -stroke 'rgba(0,0,0,0.35)' -draw "line $r,$((h - 2)) $((w - r)),$((h - 2))" \
        \( -size ${w}x${h} xc:black -fill white -stroke none -draw "roundrectangle 0,0 $((w - 1)),$((h - 1)) $r,$r" \
        -seed 3 -spread 1.5 -blur 0x0.6 \) -alpha off -compose copy_opacity -composite -compose over \
        \( +clone -background black -shadow 60x2+0+2 \) +swap -background none -layers merge +repage \
        osx-dmg-plate@2x.png
    # The shadow adds 4 pixels left and 2 above the plate (2 and 1 at 1x).
    magick osx-dmg-plate@2x.png -resize 50% osx-dmg-plate.png
}

create_osx_dmg() {
    # Generate DMG
    if ! app_exists "gm"; then
        echo "Missing GraphicsMagick skipping OSX installer creation"
        return
    fi

    if ! app_exists "python3"; then
        echo "Missing python3 skipping OSX installer creation"
        return
    fi

    if ! app_exists "rsvg-convert"; then
        echo "Missing rsvg-convert cannot create installer"
        exit 1
    fi

    echo "Generating OSX installer"

    # Generate the icon for the folder
    # using rsvg-convert
    # brew install librsvg
    rsvg-convert -h 256 "${_SRC}"/misc/etl.svg >icon.png

    # Generate the DMG background
    # using the Graphics Magick
    # brew install graphicsmagick
    # extended with white at the bottom to the window height, so the bottom
    # strip with the version is never cut off by the window, and with a plate
    # under each icon for its name
    create_osx_dmg_plate

    # A release shows its tag. A development build shows its full version in
    # the window title, and on the background the tag with the commit part
    # (243-gbb767ee) as a smaller second line under it. Both lines stay above
    # the bar Finder draws along the bottom of the window.
    local dmg_version="${ETLEGACY_SHORT_VERSION}"
    local text=(-pointsize 20 -draw "text 80,355 '${ETLEGACY_SHORT_VERSION}'")
    local text2x=(-pointsize 40 -draw "text 165,710 '${ETLEGACY_SHORT_VERSION}'")
    if [ -n "${ETLEGACY_VERSION}" ] && [ "${ETLEGACY_VERSION}" != "${ETLEGACY_SHORT_VERSION}" ]; then
        local commit="${ETLEGACY_VERSION#"${ETLEGACY_SHORT_VERSION}"-}"
        dmg_version="${ETLEGACY_VERSION}"
        text=(-pointsize 17 -draw "text 80,343 '${ETLEGACY_SHORT_VERSION}'" -pointsize 11 -draw "text 81,356 '${commit}'")
        text2x=(-pointsize 34 -draw "text 165,686 '${ETLEGACY_SHORT_VERSION}'" -pointsize 22 -draw "text 167,712 '${commit}'")
    fi
    magick convert "${_SRC}"/misc/osx-dmg-background.jpg -resize 640x360 -font "${_SRC}"/misc/din1451alt.ttf -fill 'rgb(85,85,85)' "${text[@]}" osx-dmg-plate.png -geometry +146+296 -composite osx-dmg-plate.png -geometry +410+296 -composite -background white -gravity north -extent 640x400 osx-dmg-background.jpg
    magick convert "${_SRC}"/misc/osx-dmg-background.jpg -resize 1280x720 -font "${_SRC}"/misc/din1451alt.ttf -fill 'rgb(85,85,85)' "${text2x[@]}" osx-dmg-plate@2x.png -geometry +292+592 -composite osx-dmg-plate@2x.png -geometry +820+592 -composite -background white -gravity north -extent 1280x800 osx-dmg-background@2x.jpg

    set_osx_folder_icon_tooled
    sign_osx_folder
    create_ready_osx_dmg
    sign_osx_file "etlegacy-${ETLEGACY_VERSION}.dmg"
}

sign_osx_file() {
    # Developer ID signature with the hardened runtime, which notarization requires
    if [ -z "${ETL_MACOS_SIGN_IDENTITY}" ]; then
        return
    fi
    codesign --force --timestamp --options runtime --sign "${ETL_MACOS_SIGN_IDENTITY}" "$@"
    check_exit
}

sign_osx_folder() {
    # Sign the binaries of the DMG folder when ETL_MACOS_SIGN_IDENTITY names a
    # Developer ID Application certificate in the keychain (CI releases), so
    # the DMG can be notarized. Without it the build stays as linked (ad hoc).
    if [ -z "${ETL_MACOS_SIGN_IDENTITY}" ]; then
        return
    fi

    echo "Signing the macOS binaries"
    local entitlements="${_SRC}/misc/etl.entitlements"
    local app file

    # Executables and libraries outside the app: etlded, the renderers and
    # the mod's server libraries. Executables get the entitlements, as they
    # load mod libraries that we did not sign.
    while IFS= read -r -d '' file; do
        case "$(file -b "${file}")" in
        *Mach-O*executable*) sign_osx_file --entitlements "${entitlements}" "${file}" ;;
        *Mach-O*) sign_osx_file "${file}" ;;
        esac
    done < <(find ETLegacy -type f -not -path "*.app/*" -print0)

    # The app from the inside out: its frameworks first, then the bundle
    while IFS= read -r -d '' app; do
        while IFS= read -r -d '' file; do
            sign_osx_file "${file}"
        done < <(find "${app}/Contents/Frameworks" -type f -name "*.dylib" -print0 2>/dev/null)
        sign_osx_file --entitlements "${entitlements}" "${app}"
        codesign --verify --strict --verbose=2 "${app}"
        check_exit
    done < <(find ETLegacy -type d -name "*.app" -prune -print0)
}

run_package() {
    einfo "Package..."
    cd "${BUILDDIR}"
    if detect_installed_layout; then
        ewarning "${BUILDDIR} is configured for the FHS layout, the package will not be relocatable"
    fi
    # check_exit "make package"
    # calling cpack directly we are not checking the build output anymore
    check_exit "cpack"
    # TODO: detect if osx and generate a package and a dmg installer
    if [ "${PLATFORMSYS}" == "Mac OS X" ] || [ "${PLATFORMSYS}" == "macOS" ]; then
        create_osx_dmg
    fi
}

# The install layout is the one the build directory was configured with: the command line
# only takes effect on build and generate. Sets INSTALLED_PREFIX and succeeds for an FHS tree.
detect_installed_layout() {
    local cache="${BUILDDIR}/CMakeCache.txt"

    [ "${PLATFORMSYS}" = "Linux" ] && [ -f "${cache}" ] || return 1
    grep -q '^INSTALL_DEFAULT_MODDIR:[A-Z]*=lib/etlegacy$' "${cache}" || return 1
    INSTALLED_PREFIX=$(sed -n 's/^CMAKE_INSTALL_PREFIX:[A-Z]*=//p' "${cache}")
}

# Refresh the desktop caches so the menu entry, icon and et:// handler show up
# without logging out. Skipped when staging into a DESTDIR.
update_desktop_caches() {
    [ -z "${DESTDIR}" ] || return 0

    local share="${INSTALLED_PREFIX}/share"

    if command -v update-desktop-database &>/dev/null; then
        update-desktop-database -q "${share}/applications" 2>/dev/null
    fi
    if command -v update-mime-database &>/dev/null; then
        update-mime-database "${share}/mime" 2>/dev/null
    fi
    if command -v gtk-update-icon-cache &>/dev/null && [ -f "${share}/icons/hicolor/index.theme" ]; then
        gtk-update-icon-cache -q -t -f "${share}/icons/hicolor" 2>/dev/null
    fi
    return 0
}

run_install() {
    einfo "Install..."
    cd "${BUILDDIR}"
    check_exit "make install"

    if detect_installed_layout; then
        update_desktop_caches
        case ":${PATH}:" in
            *":${INSTALLED_PREFIX}/bin:"*) ;;
            *) ewarning "${INSTALLED_PREFIX}/bin is not in PATH, add it to start etl from a shell or the menu entry" ;;
        esac
        einfo "Installed to ${INSTALLED_PREFIX}, remove it with: ./easybuild.sh uninstall"
    fi
}

run_uninstall() {
    einfo "Uninstall..."
    cd "${BUILDDIR}"
    check_exit "make uninstall"
    detect_installed_layout && update_desktop_caches
    return 0
}

run_watch_progress() {
    set -e
    printf "\033c"
    cd "${BUILDDIR}"
    # The following line will cause the mod & engine code to rebuild every time
    # cmake ..
    printf "\033c"
    cmake --build .
    printf "\033c"
    # Just a TODO thing to actually implement some tests at some point
    command echo "Run tests.."
    set +e
    exit 0
}

run_watch() {
    find "${SOURCEDIR}"/ | entr -d "${_SRC}"/easybuild.sh _watch --silent
}

handle_download() {
    if [ ! -f "$1" ]; then
        if [ -f /usr/bin/curl ]; then
            curl -O "${ETLEGACY_MIRROR}$1"
        else
            wget "${ETLEGACY_MIRROR}$1"
        fi
    fi
}

run_download() {
    einfo "Downloading packages..."
    mkdir -p "${MODMAIN}"
    cd "${MODMAIN}"
    handle_download "pak0.pk3"
    handle_download "pak1.pk3"
    handle_download "pak2.pk3"
}

run_uncrustify() {
    einfo "Uncrustify..."
    cd "${SOURCEDIR}"
    while read -r FILE; do
        uncrustify -c "${_SRC}"/uncrustify.cfg --no-backup "${FILE}"
    done < <(find . -type f -not -name "unzip.c" -name "*.c" -or -name "*.cpp" -or -name "*.glsl" -not -name "g_etbot_interface.cpp" -or -name "*.h" -or \( -name "sha*" -prune \) -or \( -name "Omnibot" -prune \))
}

run_project() {
    einfo "Project..."
    if [ -d "${PROJECTDIR}" ]; then
        rm -rf "${PROJECTDIR}"
    fi
    mkdir -p "${PROJECTDIR}"
    cd "${PROJECTDIR}"
    if [ "${PLATFORMSYS}" == "Mac OS X" ] || [ "${PLATFORMSYS}" == "macOS" ]; then
        cmake -G 'Xcode' "${cmake_args[@]}" ..
    else
        cmake "${cmake_args[@]}" ..
    fi
}

run_release() {
    einfo "Doing a release build process..."
    run_clean
    run_build
    run_package
}

run_default() {
    einfo "Default build..."
    run_clean
    run_build
    run_package
    run_install
}

run_license_year_udpate() {
    einfo "Updating license year"
    grep -El ".*Copyright \(C\) 2012-[0-9][0-9][0-9][0-9] ET\:Legacy team <mail@etlegacy\.com>.*" -R src/ | xargs sed -i "" -E "s/2012\-[0-9]{4}/2012-$(date '+%Y')/g"
    grep -El ".*Copyright \(C\) 2012-[0-9][0-9][0-9][0-9] ET\:Legacy team <mail@etlegacy\.com>.*" -R etmain/ | xargs sed -i "" -E "s/2012\-[0-9]{4}/2012-$(date '+%Y')/g"
    sed -i "" -E "s/2012\-[0-9]{4}/2012-$(date '+%Y')/g" README.md
    sed -i "" -E "s/2012\-[0-9]{4}/2012-$(date '+%Y')/g" src/sys/win_resource.rc
}

print_help() {
    ehead "ET: Legacy Easy Builder Help"
    ehead "==============================="
    ehead "clean - clean up the build"
    ehead "build - run the build process"
    ehead "generate - generate the build files"
    ehead "package - run the package process"
    ehead "install - install the game"
    ehead "uninstall - remove the files recorded by the last install"
    ehead "download - download assets"
    ehead "crust - run the uncrustify to the source"
    ehead "project - generate the project files for your platform"
    ehead "release - run the entire release process"
    ehead "updatelicense - update the lisence years for the current year"
    ehead "watch - watch for source code changes and recompile & run tests"
    ehead "help - print this help"
    echo
    einfo "Properties"
    ehead "-64, -32, -debug, -clang, -lsp, -nodb -nor2, -nodynamic, -nossl, -systemlibs"
    ehead "-noextra, -noupdate, -mod, -server, -ninja, -nopk3, -lsp"
    ehead "--build=*, --prefix=*, --osx=* --osx-arc=*"
    ehead "--fhs (Linux: bin, lib and share layout, default prefix ~/.local)"
    ehead "--silent -etpub -jaymod -nq"
    echo
}

start_script() {
    setup_sensible_defaults

    parse_commandline "$@"

    if ! $portable_install; then
        if [ "$(uname -s)" != "Linux" ]; then
            ewarning "--fhs is only supported on Linux, ignoring it"
            portable_install=true
        elif [ -z "${PREFIX_FROM_USER}" ]; then
            INSTALL_PREFIX=${HOME}/.local
        fi
    fi

    #CMD_ARGS="${@:2}"
    #CMD_ARGS=$@
    CMD_ARGS=$PARSE_CMD

    if [ -n "$silent_mode" ]; then
        print_startup
    fi

    handle_bundled_libs

    generate_configuration

    ARG_FOUND=0

    # Everything looks ok, try to run this shit!

    # Find and run the processes the user requested
    for var in "$@"; do
        for index in ${!easy_keys[*]}; do
            if [ "$var" = "${easy_keys[$index]}" ]; then
                eval "${easy_cmd[$index]}"
                ARG_FOUND=1
            fi
        done
    done

    if [ $ARG_FOUND -eq 1 ]; then
        return
    fi

    # No process was set run the default
    run_default
}

start_script "$@"

# Return to the original path
cd "${_SRC}"
