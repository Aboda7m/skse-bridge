-- SKSE-Bridge: legacy plugin host. No CommonLib dependency (see docs/AUDIT.md, option 1).
set_xmakever('2.8.2')

set_project('SKSE-Bridge')
set_version('0.9.1')  -- the only place the version is set: passed to the code as SKB_VERSION_* (main.cpp)
set_languages('c++20')
set_warnings('allextra')
set_encodings('utf-8')

add_rules('mode.debug', 'mode.releasedbg', 'mode.release')
set_defaultmode('releasedbg')

-- Accepted for build-script compatibility (--skyrim_se=y --skyrim_ae=y --skyrim_vr=y).
-- The host has no runtime-specific code, so these change nothing.
for _, name in ipairs({ 'skyrim_se', 'skyrim_ae', 'skyrim_vr' }) do
    option(name)
        set_default(false)
        set_showmenu(true)
        set_description('Ignored by SKSE-Bridge (runtime independent)')
    option_end()
end

-- TEST-ONLY tracing (src/trace.cpp, docs/TRACE.md). Off by default: a normal/release build contains none of it.
--   xmake f -m releasedbg --trace=y   then   xmake
option('trace')
    set_default(false)
    set_showmenu(true)
    set_description('Build the test-only trace logger (SKSE-Bridge-trace.jsonl). Never ship a DLL built with this.')
option_end()

target('SKSE-Bridge')
    set_kind('shared')
    set_arch('x64')
    add_files('src/*.cpp')
    add_headerfiles('src/*.h')
    add_defines('UNICODE', '_UNICODE')
    -- Host version from set_version() above, so the log and SKSEPlugin_Version always match the build.
    on_load(function(target)
        local v = (target:version() or '0.0.0'):split('%.')
        for i, key in ipairs({ 'MAJOR', 'MINOR', 'PATCH' }) do
            target:add('defines', 'SKB_VERSION_' .. key .. '=' .. (tonumber(v[i]) or 0))
        end
    end)
    if has_config('trace') then
        add_defines('SKB_TRACE=1')
    end
    add_syslinks('kernel32', 'user32', 'version', 'bcrypt', 'shell32', 'ole32', 'oleaut32', 'uuid')
    add_cxxflags('cl::/EHsc', 'cl::/permissive-', 'cl::/Zc:preprocessor')
    -- static CRT: the host must load without a VC++ redistributable dependency of its own
    set_runtimes(is_mode('debug') and 'MTd' or 'MT')

    after_build(function(target)
        local mods = os.getenv('XSE_TES5_MODS_PATH')
        local game = os.getenv('XSE_TES5_GAME_PATH')
        local dest = mods and path.join(mods, 'SKSE-Bridge', 'SKSE', 'Plugins')
            or (game and path.join(game, 'Data', 'SKSE', 'Plugins'))
        if dest then
            os.mkdir(dest)
            os.trycp(target:targetfile(), dest)
            if not os.isfile(path.join(dest, 'LegacyHost.ini')) then
                os.trycp(path.join(os.projectdir(), 'dist', 'LegacyHost.ini'), dest)
            end
        end
    end)

-- SKSE-Bridge Mover: GUI that moves plugin DLLs between Data\SKSE\Plugins and Legacy (tools/mover). Shares the PE reader and
-- the placement rules with the DLL. Ships in Data\SKSE\Plugins\SKSE-Bridge\, where the DLL's startup check looks for it.
target('SKSE-Bridge-Mover')
    set_kind('binary')
    set_arch('x64')
    add_files('tools/mover/mover.cpp', 'tools/mover/mo2.cpp', 'tools/mover/vfs.cpp', 'tools/mover/ui.cpp', 'tools/mover/controls.cpp',
        'tools/mover/list.cpp', 'tools/mover/mover.rc')
    add_files('src/pe.cpp', 'src/util.cpp', 'src/idscan.cpp', 'src/insnlen.cpp', 'src/placement.cpp', 'src/loadrules.cpp', 'src/alprobe.cpp', 'src/evidence.cpp')
    add_defines('UNICODE', '_UNICODE')
    on_load(function(target)
        local v = (target:version() or '0.0.0'):split('%.')
        for i, key in ipairs({ 'MAJOR', 'MINOR', 'PATCH' }) do
            target:add('defines', 'SKB_VERSION_' .. key .. '=' .. (tonumber(v[i]) or 0))
        end
    end)
    add_syslinks('kernel32', 'user32', 'gdi32', 'gdiplus', 'comctl32', 'shell32', 'ole32', 'uuid', 'advapi32', 'version', 'bcrypt', 'uxtheme')
    add_cxxflags('cl::/EHsc', 'cl::/permissive-', 'cl::/Zc:preprocessor')
    -- GUI app; the manifest comes from mover.rc (visual styles, DPI awareness), so the linker must not add its own
    add_ldflags('/SUBSYSTEM:WINDOWS', '/MANIFEST:NO', { force = true })
    set_runtimes(is_mode('debug') and 'MTd' or 'MT')

    after_build(function(target)
        local mods = os.getenv('XSE_TES5_MODS_PATH')
        local game = os.getenv('XSE_TES5_GAME_PATH')
        local dest = mods and path.join(mods, 'SKSE-Bridge', 'SKSE', 'Plugins', 'SKSE-Bridge')
            or (game and path.join(game, 'Data', 'SKSE', 'Plugins', 'SKSE-Bridge'))
        if dest then
            os.mkdir(dest)
            os.trycp(target:targetfile(), dest)
        end
    end)
