#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the actual private source-identity guard with QtCore in the matching container.
No test export or installed application is needed; /src is read-only.
"""
import json
from pathlib import Path
import shlex
import subprocess

source = Path('/src/libs/ui/KisDocument.cpp').read_text()
start = source.index('class UnnamedRecoveryFile\n')
end = source.index('\n};', start) + 3
helper = source[start:end]
cpp = r'''#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QDir>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include <cassert>
#include <iostream>
static QString location;
struct KisAutoSaveRecoveryDialog { static QString autoSaveLocation() { return location; } };
struct KisUsageLogger { static void log(const QString &) {} };
''' + helper + r'''
static void put(const QString &path, const QByteArray &bytes = "original") {
    QFile file(path); assert(file.open(QIODevice::WriteOnly));
    assert(file.write(bytes) == bytes.size()); file.close();
}
int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir root; assert(root.isValid());
    location = root.path();
    const QString path = location + "/.krita-123-fixture-autosave.kra";
    const QString saved = location + "/saved.kra";
    auto run = [&](const char *name, auto test) {
        QFile::remove(path); QFile::remove(saved); put(path);
        test(); std::cout << name << " passed\n";
    };
    run("unchanged exact source removed", [&] {
        UnnamedRecoveryFile guard; guard.capture(path); guard.removeIfUnchanged(saved);
        assert(!QFile::exists(path));
    });
    run("ordinary document preserved", [&] {
        put(saved); UnnamedRecoveryFile guard; guard.capture(saved); guard.removeIfUnchanged(location + "/other.kra");
        assert(QFile::exists(saved) && QFile::exists(path));
    });
    run("same bytes replacement preserved", [&] {
        UnnamedRecoveryFile guard; guard.capture(path);
        assert(QFile::remove(path)); put(path); guard.removeIfUnchanged(saved);
        assert(QFile::exists(path));
    });
    run("in-place changed bytes preserved", [&] {
        UnnamedRecoveryFile guard; guard.capture(path); put(path, "modified");
        guard.removeIfUnchanged(saved); assert(QFile::exists(path));
    });
    run("symlink replacement preserved", [&] {
        UnnamedRecoveryFile guard; guard.capture(path); put(saved);
        assert(QFile::remove(path)); assert(QFile::link(saved, path));
        guard.removeIfUnchanged(location + "/other.kra");
        assert(QFileInfo(path).isSymLink() && QFile::exists(saved));
    });
    run("symlink source never captured", [&] {
        put(saved); assert(QFile::remove(path)); assert(QFile::link(saved, path));
        UnnamedRecoveryFile guard; guard.capture(path); guard.removeIfUnchanged(location + "/other.kra");
        assert(QFileInfo(path).isSymLink() && QFile::exists(saved));
    });
    run("chosen destination preserved", [&] {
        UnnamedRecoveryFile guard; guard.capture(path); guard.removeIfUnchanged(path);
        assert(QFile::exists(path));
    });
    run("hardlink destination preserved", [&] {
        assert(::link(QFile::encodeName(path).constData(), QFile::encodeName(saved).constData()) == 0);
        UnnamedRecoveryFile guard; guard.capture(path); guard.removeIfUnchanged(saved);
        assert(QFile::exists(path) && QFile::exists(saved));
    });
    run("replaced destination preserved", [&] {
        UnnamedRecoveryFile guard; guard.capture(path); assert(QFile::remove(path)); put(path, "saved pixels");
        guard.removeIfUnchanged(path); assert(QFile::exists(path));
    });
    run("source outside autosave location preserved", [&] {
        QTemporaryDir other; const QString external = other.path() + "/.krita-123-fixture-autosave.kra";
        put(external); UnnamedRecoveryFile guard; guard.capture(external); guard.removeIfUnchanged(saved);
        assert(QFile::exists(external));
    });
    run("rejected identity never retried", [&] {
        const QString backup = location + "/backup";
        UnnamedRecoveryFile guard; guard.capture(path); assert(QFile::rename(path, backup)); put(path);
        guard.removeIfUnchanged(saved); assert(guard.matchesPath(path));
        assert(QFile::remove(path)); assert(QFile::rename(backup, path));
        guard.removeIfUnchanged(saved); assert(QFile::exists(path));
    });
    return 0;
}
'''
out = Path('/out')
(out / 'native-identity.cpp').write_text(cpp)
flags = shlex.split(subprocess.check_output(['pkg-config', '--cflags', '--libs', 'Qt5Core'], text=True))
subprocess.run(['c++', '-std=c++17', '-fPIC', '-Wall', '-Wextra', str(out / 'native-identity.cpp'),
                '-o', str(out / 'native-identity')] + flags, check=True)
result = subprocess.run([str(out / 'native-identity')], capture_output=True, text=True)
print(result.stdout, end='')
print(result.stderr, end='')
checks = result.stdout.splitlines()
(out / 'native-identity.json').write_text(json.dumps({'status': 'passed' if result.returncode == 0 else 'failed',
                                                     'checks': checks, 'exit_code': result.returncode}, indent=2) + '\n')
raise SystemExit(result.returncode)
