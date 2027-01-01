#!/usr/bin/env python3
"""Headless contract test using a fake installed executable, never stock Krita."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

launcher = Path(__file__).resolve().with_name("launch.sh")
with tempfile.TemporaryDirectory(prefix="skrita-launcher-") as directory:
    root = Path(directory)
    prefix = root / "install with spaces"
    binary = prefix / "bin/krita"
    binary.parent.mkdir(parents=True)
    (prefix / "lib/x86_64-linux-gnu/plugins").mkdir(parents=True)
    binary.write_text("#!/usr/bin/python3\nimport os,sys,json\nprint(json.dumps({'env':dict(os.environ),'args':sys.argv[1:]}))\n")
    binary.chmod(0o700)
    stock = root / "stock"
    stock.mkdir()
    marker = stock / "kritarc"
    marker.write_text("unchanged")
    env = dict(os.environ, HOME=str(stock), SKRITA_PREFIX=str(prefix),
               SKRITA_PROFILE=str(root / "private profile"), XDG_CONFIG_HOME=str(stock),
               XDG_DATA_DIRS=str(stock), QT_PLUGIN_PATH=str(stock),
               KRITA_RESOURCE_PATH=str(stock), KRITA_PLUGIN_PATH=str(stock),
               EXTRA_RESOURCE_DIRS=str(stock), KIS_TEST_PREFIX_PATH=str(stock),
               QT_QPA_PLATFORM_PLUGIN_PATH=str(stock), QML2_IMPORT_PATH=str(stock),
               QML_IMPORT_PATH=str(stock), QT_QUICK_CONTROLS_STYLE_PATH=str(stock))
    result = subprocess.run([str(launcher), "--version", "a file.kra"], env=env,
                            check=True, text=True, capture_output=True)
    output = json.loads(result.stdout)
    profile = root / "private profile"
    for key, suffix in {"HOME":"home", "XDG_CONFIG_HOME":"config", "XDG_DATA_HOME":"data",
                        "XDG_CACHE_HOME":"cache", "XDG_STATE_HOME":"state",
                        "XDG_RUNTIME_DIR":"runtime", "TMPDIR":"tmp"}.items():
        assert output["env"][key] == str(profile / suffix), key
    assert output["args"] == ["--resource-location", str(profile / "resources"), "--version", "a file.kra"]
    assert output["env"]["XDG_DATA_DIRS"] == str(prefix / "share") + ":/usr/local/share:/usr/share"
    assert output["env"]["XDG_CONFIG_DIRS"] == str(profile / "config")
    assert str(stock) not in output["env"]["QT_PLUGIN_PATH"]
    assert str(prefix / "lib/x86_64-linux-gnu/plugins") in output["env"]["QT_PLUGIN_PATH"].split(":")
    assert str(prefix / "lib/x86_64-linux-gnu") in output["env"]["LD_LIBRARY_PATH"].split(":")
    for key in ("QML2_IMPORT_PATH", "QML_IMPORT_PATH", "QT_QUICK_CONTROLS_STYLE_PATH"):
        assert str(stock) not in output["env"][key], key
    assert "KRITA_RESOURCE_PATH" not in output["env"]
    assert "KRITA_PLUGIN_PATH" not in output["env"]
    for key in ("EXTRA_RESOURCE_DIRS", "KIS_TEST_PREFIX_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"):
        assert key not in output["env"], key
    assert (profile / "runtime").stat().st_mode & 0o777 == 0o700
    assert marker.read_text() == "unchanged"
    for args in (["--resource-location", str(stock)], ["--resource-location=" + str(stock)]):
        assert subprocess.run([str(launcher), *args], env=env, capture_output=True).returncode == 2
    env["SKRITA_PREFIX"] = str(root / "missing")
    assert subprocess.run([str(launcher)], env=env, capture_output=True).returncode == 2
print("PASS: private HOME/XDG/resources/runtime, argument forwarding, override refusal, missing build")
