project('wayyounger', 'c',
  version : '0.1.0',
  default_options : ['c_std=c11', 'warning_level=2'],
)

wayland_client = dependency('wayland-client')
wayland_protos = dependency('wayland-protocols')
wayland_scanner = find_program('wayland-scanner')

wl_proto_dir = wayland_protos.get_variable('pkgdatadir')

xdg_shell_xml = wl_proto_dir / 'stable' / 'xdg-shell' / 'xdg-shell.xml'

xdg_shell_header = custom_target(
  'xdg-shell-client-header',
  input : xdg_shell_xml,
  output : 'xdg-shell-client-protocol.h',
  command : [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

xdg_shell_code = custom_target(
  'xdg-shell-client-code',
  input : xdg_shell_xml,
  output : 'xdg-shell-client-protocol.c',
  command : [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

layer_shell_xml = meson.current_source_dir() / 'protocol' / 'wlr-layer-shell-unstable-v1.xml'

layer_shell_header = custom_target(
  'wlr-layer-shell-client-header',
  input : layer_shell_xml,
  output : 'wlr-layer-shell-unstable-v1-client-protocol.h',
  command : [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

layer_shell_code = custom_target(
  'wlr-layer-shell-client-code',
  input : layer_shell_xml,
  output : 'wlr-layer-shell-unstable-v1-client-protocol.c',
  command : [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

executable('wayyounger',
  'main.c',
  xdg_shell_header,
  xdg_shell_code,
  layer_shell_header,
  layer_shell_code,
  dependencies : [wayland_client],
  install : true,
)
