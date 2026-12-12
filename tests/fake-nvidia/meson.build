#under the names FFmpeg looks for, in a folder of their own that only the tests for them look in
fake_nvidia = []
foreach name : ['cuda', 'nvidia-encode']
  fake_nvidia += shared_library(
    name,
    'fake-nvidia.c',
    c_args: ['-D_GNU_SOURCE'],
    gnu_symbol_visibility: 'hidden',
    soversion: '1',
    dependencies: [ffnvcodec_dep, avcodec_dep, avutil_dep, opengl_dep],
  )
endforeach

fake_nvidia_env = environment()
fake_nvidia_env.prepend('LD_LIBRARY_PATH', meson.current_build_dir())

fake_nvidia_unshared_env = environment()
fake_nvidia_unshared_env.prepend('LD_LIBRARY_PATH', meson.current_build_dir())
fake_nvidia_unshared_env.set('WAYTATOR_FAKE_NVIDIA_UNSHARED', '1')
