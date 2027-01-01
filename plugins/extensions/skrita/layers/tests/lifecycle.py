# SPDX-License-Identifier: GPL-2.0-or-later
"""Layer lifecycle checks that return to Krita's outer event loop between phases.

Do not replace the continuations with processEvents/qWait, or read activeNode()
before checking the model. Krita intentionally postpones synchronized dummy and
activation events during recursive event handling; activeNode() forcibly flushes
those events and would hide a broken lifecycle test.
"""
import hashlib
import json
import os
from pathlib import Path
import time
import traceback

from krita import Krita, Extension
from PyQt5.QtCore import QObject, QEvent, QTimer, QByteArray
from PyQt5.QtWidgets import QApplication, QWidget, QTreeView, QSpinBox, QSlider, QDockWidget, QToolBar


class Probe(Extension):
    def setup(self):
        self.started = False
        self.checks = []
        self.observations = []
        self.output = Path(os.environ['SKRITA_LAYER_OUTPUT'])

    def createActions(self, window):
        if self.started:
            return
        self.started = True
        self.window = window.qwindow()
        if os.environ['SKRITA_LAYER_TIMING'] == 'first-paint':
            self.watch = FirstPaint(self, self.window)
            QApplication.instance().installEventFilter(self.watch)
        else:
            QTimer.singleShot(1800, self.start)

    def check(self, value, name):
        self.checks.append(dict(name=name, passed=bool(value)))
        print(('PASS ' if value else 'FAIL ') + name, flush=True)
        if not value:
            raise AssertionError(name)

    def panel(self):
        return self.window.findChild(QWidget, 'skrita_overlay_layers')

    def ready(self):
        panel = self.panel()
        tree = panel.findChild(QTreeView) if panel else None
        spin = panel.findChild(QSpinBox, 'skrita_layer_opacity_percent') if panel else None
        return bool(tree is not None and tree.model() is not None
                    and tree.model().rowCount() == 1 and tree.currentIndex().isValid()
                    and spin is not None and spin.isEnabled() and spin.value() == 100)

    def inspect(self, doc, stage):
        panel = self.panel()
        tree = panel.findChild(QTreeView)
        spin = panel.findChild(QSpinBox, 'skrita_layer_opacity_percent')
        slider = panel.findChild(QSlider, 'skrita_layer_opacity_slider')
        model = tree.model()
        names = [model.index(i, 0).data() for i in range(model.rowCount())]
        self.observations.append(dict(stage=stage, model=model.metaObject().className(),
                                      rows=model.rowCount(), names=names,
                                      selected=tree.currentIndex().data(),
                                      opacity=spin.value(), opacityEnabled=spin.isEnabled()))
        self.check(model.metaObject().className() == 'KisNodeModel', stage + ': actual native node model')
        self.check(tree.isEnabled() and names == ['Background'], stage + ': exactly one Background row')
        self.check(tree.currentIndex().data() == 'Background', stage + ': native active layer selected')
        self.check(spin.isEnabled() and spin.value() == 100 and slider.isEnabled() and slider.value() == 100,
                   stage + ': opacity is enabled at 100 percent')
        children = doc.rootNode().childNodes()
        self.check(len(children) == 1 and children[0].type() == 'paintlayer', stage + ': original native paint layer')
        self.check(not any(d.isVisible() for d in self.window.findChildren(QDockWidget)), stage + ': native dockers stay hidden')
        self.check(sorted(t.objectName() for t in self.window.findChildren(QToolBar) if t.isVisible()) == ['skrita_compact_toolbar', 'skrita_menu_bar'],
                   stage + ': compact toolbar owns shell')
        self.window.grab().save(str(self.output / (stage + '.png')))

    @staticmethod
    def digest(doc):
        return hashlib.sha256(bytes(doc.pixelData(0, 0, doc.width(), doc.height()))).hexdigest()

    def steps(self):
        app = Krita.instance()
        win = app.activeWindow()
        self.window.resize(1440, 1000)
        if os.environ.get('SKRITA_LAYER_DOCUMENT'):
            yield (lambda: app.activeDocument() is not None and self.ready(), 'argument model ready')
            doc = app.activeDocument()
            self.inspect(doc, 'argument')
            self.check(not doc.modified(), 'argument: opening KRA does not dirty document')
            self.check(self.digest(doc) == os.environ['SKRITA_LAYER_DIGEST'], 'argument: KRA pixels preserved')
        else:
            self.check(not app.documents(), 'startup: no synthetic document')
            doc = app.createDocument(64, 48, 'Single Background lifecycle', 'RGBA', 'U8', 'sRGB-elle-V2-srgbtrc.icc', 72)
            win.addView(doc)
            # This yield is the synchronization boundary. No node selection or
            # synchronous-event flush is used to make the assertion pass.
            yield (self.ready, 'first model ready')
            self.inspect(doc, 'created')
            node = doc.rootNode().childNodes()[0]
            node.setPixelData(QByteArray(bytes([0x17, 0x52, 0xD1, 0xFF]) * (16 * 12)), 3, 4, 16, 12)
            doc.refreshProjection()
            doc.waitForDone()
            pixels = self.digest(doc)
            doc.setBatchmode(True)
            self.check(doc.saveAs(str(self.output / 'single.kra')), 'created: native KRA save')
            self.check(self.digest(doc) == pixels, 'created: save preserves pixels')
            (self.output / 'digest').write_text(pixels)
            doc.setModified(False)
            self.check(doc.close(), 'created: document closes')
            yield (lambda: not app.documents() and self.panel().findChild(QTreeView).model() is None, 'closed model detached')
            self.check(not self.panel().findChild(QTreeView).isEnabled(), 'closed: tree disabled')
            self.check(not self.panel().findChild(QSpinBox, 'skrita_layer_opacity_percent').isEnabled(), 'closed: opacity disabled')
            doc = app.openDocument(str(self.output / 'single.kra'))
            self.check(doc is not None, 'reopened: native KRA opens')
            win.addView(doc)
            yield (self.ready, 'reopened model ready')
            self.inspect(doc, 'reopened')
            self.check(self.digest(doc) == pixels and not doc.modified(), 'reopened: actual pixels and clean state preserved')
        doc.setModified(False)
        self.check(doc.close(), 'final document closes')
        yield (lambda: not app.documents(), 'final close completes')

    def start(self):
        self.phases = self.steps()
        self.advance()

    def advance(self):
        try:
            self.condition, self.label = next(self.phases)
            self.deadline = time.monotonic() + 3
            QTimer.singleShot(0, self.poll)
        except StopIteration:
            self.finish()
        except Exception:
            self.fail()

    def poll(self):
        try:
            if self.condition():
                self.check(True, self.label)
                self.advance()
            elif time.monotonic() >= self.deadline:
                raise AssertionError('Timed out: ' + self.label)
            else:
                QTimer.singleShot(20, self.poll)
        except Exception:
            self.fail()

    def finish(self):
        (self.output / 'result.json').write_text(json.dumps(dict(status='passed', checks=self.checks, observations=self.observations), indent=2))
        QTimer.singleShot(0, self.window.close)

    def fail(self):
        error = traceback.format_exc()
        print(error, flush=True)
        (self.output / 'result.json').write_text(json.dumps(dict(status='failed', checks=self.checks, observations=self.observations, error=error), indent=2))
        os._exit(1)


class FirstPaint(QObject):
    def __init__(self, probe, window):
        super().__init__(window)
        self.probe, self.window = probe, window

    def eventFilter(self, watched, event):
        if watched == self.window and event.type() == QEvent.Paint and self.window.findChild(QWidget, 'skrita_empty_shell'):
            QApplication.instance().removeEventFilter(self)
            QTimer.singleShot(0, self.probe.start)
        return False


Krita.instance().addExtension(Probe(Krita.instance()))
