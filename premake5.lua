-- Premake5 script for TrueYZ
-- Generates project files for building the TrueYZ CLI tool.

workspace "TrueYZ"
    staticruntime "on"
    warnings "Extra"
    configurations { "Debug", "Release" }
    platforms { "x64", "x86" }
    location "build"
    startproject "trueyz"

    filter "platforms:x64"
        architecture "x86_64"

    filter "platforms:x86"
        architecture "x86"

    filter "system:linux"
        systemversion "latest"

    filter "system:windows"
        systemversion "latest"

        defines {
            "NOMINMAX",
            "WIN32_LEAN_AND_MEAN",
            "_CRT_SECURE_NO_WARNINGS"
        }

    filter { "system:windows", "not action:vs*" }
        linkoptions { "-static" }

    filter {}

project "trueyz"
    kind "ConsoleApp"
    language "C"
    cdialect "C99"

    targetdir ("bin/%{cfg.buildcfg}/%{cfg.platform}")
    objdir ("obj/%{cfg.buildcfg}/%{cfg.platform}")

    files {
        "trueyz_cli.c",
        "trueyz.c",
        "trueyz.h"
    }

    includedirs { "." }

    defines { "TRUEYZ_STATE=TRUEYZ_STATE_SCRATCH" }

    filter "configurations:Debug"
        symbols "On"
        optimize "Off"
        omitframepointer "Off"
        defines { "_DEBUG" }

    filter "configurations:Release"
        symbols "Off"
        optimize "Speed"
        omitframepointer "On"
        defines { "NDEBUG" }
        linktimeoptimization "On"

    filter { "configurations:Debug", "platforms:x64", "not toolset:gcc" }
        sanitize { "Address", "UndefinedBehavior" }

    filter {}
