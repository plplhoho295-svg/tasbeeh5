# After each build, merge bootloader + partitions + app into one file
# that is flashed at address 0x0.
Import("env")

def merge(source, target, env):
    parts = []
    for offset, path in env.get("FLASH_EXTRA_IMAGES", []):
        parts += [offset, env.subst(path)]
    parts += [env.subst("$ESP32_APP_OFFSET"), env.subst("$BUILD_DIR/${PROGNAME}.bin")]
    out = env.subst("$BUILD_DIR/tasbeeh-merged.bin")
    tool = env.PioPlatform().get_package_dir("tool-esptoolpy") + "/esptool.py"
    cmd = ['"$PYTHONEXE"', '"%s"' % tool, "--chip", "esp32s3", "merge_bin",
           "-o", '"%s"' % out, "--flash_mode", "dio", "--flash_freq", "80m",
           "--flash_size", "16MB"]
    cmd += ['"%s"' % p for p in parts]
    env.Execute(" ".join(cmd))

env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", merge)
