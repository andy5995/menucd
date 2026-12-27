test('version', menucd_exe, args: ['-v'])

core_dep = declare_dependency(
    link_with: core_lib,
    include_directories: include_directories('..'),
)

test_core = executable('test_core', 'test_core.c', dependencies: core_dep)
test('core', test_core)

test_quit = executable('test_quit', 'test_quit.c', dependencies: core_dep)
test(
    'wrapper',
    find_program('sh'),
    args: [files('test_wrapper.sh'), menucd_exe, test_quit],
)
