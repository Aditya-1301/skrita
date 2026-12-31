"""Run inside kritarunner; all artifacts belong to the disposable runner directory."""
import hashlib
import json
from pathlib import Path
import traceback
from krita import Krita, InfoObject
from PyQt5.QtGui import QImage


def require(value, message):
    if not value:
        raise RuntimeError(message)


def run(args):
    root = Path(args[0])
    report = {'status': 'failed', 'scope': 'native document service baseline',
              'krita_version': Krita.instance().version()}
    docs = []
    try:
        app = Krita.instance()
        doc = app.createDocument(64, 48, 'Disposable ADI-24 sketch', 'RGBA', 'U8',
                                 'sRGB-elle-V2-srgbtrc.icc', 72)
        require(doc, 'createDocument failed')
        docs.append(doc)
        doc.setBatchmode(True)
        for node in doc.rootNode().childNodes():
            node.remove()
        # BGRA U8: opaque paper, a sparse ink stroke, and hidden diagnostic pixels.
        paper = bytes([240, 240, 240, 255]) * (64 * 48)
        ink = bytearray(64 * 48 * 4)
        for x in range(8, 56):
            y = 12 + x // 4
            for dy in range(3):
                offset = ((y + dy) * 64 + x) * 4
                ink[offset:offset + 4] = bytes([30, 60, 90, 255])
        sources = [('Paper', paper, True), ('Ink', bytes(ink), True),
                   ('Hidden guide', bytes([255, 0, 0, 255]) * (64 * 48), False)]
        for name, pixels, visible in sources:
            node = doc.createNode(name, 'paintlayer')
            require(doc.rootNode().addChildNode(node, None), 'addChildNode failed')
            require(node.setPixelData(pixels, 0, 0, 64, 48), 'setPixelData failed')
            node.setVisible(visible)
        doc.refreshProjection()
        doc.waitForDone()

        def snapshot(document):
            return [{'name': n.name(), 'type': n.type(), 'visible': n.visible(),
                     'opacity': n.opacity(),
                     'sha256': hashlib.sha256(bytes(n.pixelData(0, 0, 64, 48))).hexdigest()}
                    for n in document.rootNode().childNodes()]

        before = snapshot(doc)
        require([n['name'] for n in before] == [s[0] for s in sources], 'layer order mismatch')
        for node, (_, pixels, _) in zip(doc.rootNode().childNodes(), sources):
            require(bytes(node.pixelData(0, 0, 64, 48)) == pixels, 'initial layer pixel mismatch')
        projection = bytes(doc.pixelData(0, 0, 64, 48))
        require(doc.saveAs(str(root / 'sketch.kra')), 'KRA save failed')
        doc.setModified(False)
        require(doc.close(), 'close failed')
        docs.remove(doc)
        reopened = app.openDocument(str(root / 'sketch.kra'))
        require(reopened, 'KRA reopen failed')
        docs.append(reopened)
        reopened.setBatchmode(True)
        reopened.refreshProjection()
        reopened.waitForDone()
        require((reopened.width(), reopened.height()) == (64, 48), 'dimensions changed')
        require(snapshot(reopened) == before, 'layer order/state/pixels changed on reopen')
        require(bytes(reopened.pixelData(0, 0, 64, 48)) == projection, 'projection changed on reopen')
        config = InfoObject()
        config.setProperty('alpha', True)
        require(reopened.exportImage(str(root / 'sketch.png'), config), 'PNG export failed')
        image = QImage(str(root / 'sketch.png'))
        require(not image.isNull() and (image.width(), image.height()) == (64, 48), 'PNG invalid')
        # Independent oracle: every exported pixel, including stroke and hidden-layer exclusion.
        for y in range(48):
            for x in range(64):
                on_stroke = 8 <= x < 56 and 12 + x // 4 <= y < 15 + x // 4
                expected = (90, 60, 30, 255) if on_stroke else (240, 240, 240, 255)
                require(image.pixelColor(x, y).getRgb() == expected,
                        'PNG pixel mismatch at {},{}'.format(x, y))
        report.update(status='passed', dimensions=[64, 48], layers=before,
                      png_pixels_checked=64 * 48,
                      projection_sha256=hashlib.sha256(projection).hexdigest())
    except Exception:
        report['error'] = traceback.format_exc()
    finally:
        for doc in docs:
            doc.setModified(False)
            doc.close()
        (root / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
        print(json.dumps(report), flush=True)
