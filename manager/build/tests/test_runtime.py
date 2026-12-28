"""Exercise relocation, launcher arguments and the actual GPU probe decision."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

build = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(build))
import prepare_runtime as runtime


with tempfile.TemporaryDirectory() as td:
    root = Path(td)
    (root / "atl").mkdir()
    launcher = root / "AppRun"
    launcher.write_text("#!/bin/sh\n# old runtime, edited comments\n")
    library = root / "atl/library"
    boot = root / "atl/boot.oat"
    original = b"/tmp/atl32\x00\xff" * 1000
    library.write_bytes(original)
    boot.write_bytes(original)
    (root / "atl/link").symlink_to(boot)
    (root / "atl/empty").touch()
    waiting = [root / "atl/sys/lib" / name for name in runtime.WAITING]
    waiting[0].parent.mkdir(parents=True)
    for path in waiting:
        path.write_bytes(b"\n\0\0/dev/random\0/dev/urandom\0\0")
    gtk = waiting[0].with_name("libgtk-4.so.1")
    program = b"#define A (1u << 2)\n#define B (1u << 10)\nuint c = d >> 16u;\n"
    gtk.write_bytes(b"modifiers\0\0" + runtime.EXPORT + b"\0EGL_KHR\0" + program)
    runtime.prepare(root)
    assert gtk.read_bytes() == (b"modifiers\0\0\0EGL_NONE_image_dma_buf_export\0\0EGL_KHR\0"
                                b"#define A (1u<<2u )\n#define B (1u<<10u )\nuint c = d >> 16u;\n")
    for program in (b"", b"(1u << 2) + (4u >> 1)"):  # no programs, or a shift in another spelling: stop the build
        gtk.write_bytes(program)
        try:
            runtime.shift_by_unsigned(gtk)
            raise AssertionError(program)
        except ValueError:
            assert gtk.read_bytes() == program
    for path in waiting:
        assert path.read_bytes() == b"\n\0\0/dev/null\0\0\0/dev/urandom\0\0"
    try:
        runtime.skip_random_wait(waiting[0].parent)
        raise AssertionError("a library without the text must stop the build")
    except ValueError:
        pass
    assert library.read_bytes() == original.replace(b"/tmp/atl32", b"/tmp/atlnr")
    assert boot.read_bytes() == original
    assert (root / "atl/link").is_symlink()
    assert os.access(launcher, os.X_OK)
    subprocess.run(["sh", "-n", launcher], check=True)

    # Use the same template with a disposable root and a stand-in for the
    # armel loader. No access to real /tmp/atlnr or a running compositor.
    prefix = root / "prefix"
    launcher.write_text(runtime.launcher(prefix))
    loader = root / "atl/sys/lib/ld-linux.so.3"
    loader.write_text("""#!/bin/sh
case "$*" in
  *atlglprobe)
    if [ "$ATL_GL_PROBE_WAYLAND" = 1 ]; then
      printf '%s\\n' wl_rc=0 wl_result=ok wl_swap=ok wl_gles_major=3
    else
      printf '%s\\n' result=no-display egl_load=ok
      exit 1
    fi ;;
  *) printf '%s\\n' "$@" ;;
esac
""")
    loader.chmod(0o755)
    probe = root / "atl/bin/atlglprobe"
    probe.parent.mkdir()
    probe.touch()
    env = dict(PATH=os.environ["PATH"], ATL_GPU_WL="1", ATL_LG_EGL=str(probe), ATL_LG_GLES=str(probe))

    def launch(*args, **settings):
        return subprocess.check_output(["sh", launcher, *args], env=dict(env, **settings), text=True)

    info = launch(ATL_GL_PROBE_ONLY="1", ATL_GL_PROBE_WINDOW="0")
    assert "decision=ATL_GL=sw" in info and "wl_result=" not in info, info
    info = launch(ATL_GL_PROBE_ONLY="1")
    assert "decision=ATL_GL=lg GSK=ngl" in info and "wl_result=ok" in info, info
    args = launch("demo name.apk", "-l", "Main", ATL_GL="sw").splitlines()
    assert args[-3:] == ["demo name.apk", "-l", "Main"]
    assert f"-Xcompiler:{prefix}/atl/bin/dex2oat-nr" in args

    def first_libraries(asked):
        paths = [a for a in launch("arg", ATL_GL=asked).splitlines() if a.endswith(":/usr/lib:/lib")]
        return paths[0].split(":")[0] if paths else ""

    assert first_libraries("lg").endswith("/wl") and first_libraries("").endswith("/wl") and not first_libraries("sw")
    loader.write_text(loader.read_text().replace("wl_swap=ok", "wl_swap=failed"))
    for kept in Path(td).glob("prefix-lg-gl-*/probe.txt"):
        kept.unlink()
    assert not first_libraries("lg").endswith("/wl")  # not proven to draw: ours, as before
    assert launch("arg", ATL_GL="sw", ATL_EXEC="nrui").splitlines()[-2:] == ["nrui", "arg"]
print("Runtime relocation, GL probe, launcher and manager entry points passed")
