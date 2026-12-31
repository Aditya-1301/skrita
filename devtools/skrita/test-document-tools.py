#!/usr/bin/env python3
"""Static contracts only: no compiling, display, container, profile, or artwork.

Parent integration must separately build and run the documented pixel/UI checks.
"""
import argparse
import pathlib
import re
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=pathlib.Path, default=pathlib.Path(__file__).resolve().parents[2])
    parser.add_argument("--ui-library", type=pathlib.Path)
    args = parser.parse_args()
    root = args.root.resolve()
    header = (root / "plugins/extensions/skrita/DocumentTools.h").read_text()
    native = (root / "libs/ui/KisDocument.cpp").read_text()
    config = (root / "libs/ui/kis_config.cc").read_text()
    native_view = (root / "libs/ui/KisView.cpp").read_text()
    workspace = (root / "plugins/extensions/skrita/SkritaWorkspace.cpp").read_text()
    failures = []
    checks = 0

    def check(ok, description):
        nonlocal checks
        checks += 1
        print(("PASS " if ok else "FAIL ") + description)
        if not ok:
            failures.append(description)

    def body(source, signature):
        start = source.index(signature)
        begin = source.index("{", start)
        depth = 1
        for pos in range(begin + 1, len(source)):
            depth += (source[pos] == "{") - (source[pos] == "}")
            if not depth:
                return source[begin + 1:pos]
        raise ValueError("Unclosed function: " + signature)

    check(bool(re.search(r"inline void addSkritaDocumentTools\(QMenu \*fileMenu, KisViewManager \*view\)", header)),
          "global inline integration entry point has the requested signature")
    check("Q_OBJECT" not in header and ".moc" not in header,
          "component does not require moc")
    install = body(header, "inline void addSkritaDocumentTools(")
    check("!fileMenu || !view" in install and "FindDirectChildrenOnly" in install,
          "null and repeated installation guards exist")
    initialize = body(header, "inline void initializeRecoveryInterval()")
    check('!config.hasKey("AutoSaveInterval")' in initialize and
          '!config.isEntryImmutable("AutoSaveInterval")' in initialize and
          "setRecoveryInterval(30)" in initialize,
          "30-second initialization is guarded by preference absence and mutability")
    check('m_cfg( KSharedConfig::openConfig()->group(""))' in config and
          'KSharedConfig::openConfig()->group(QString())' in header,
          "component and native KisConfig address the same root preference group")
    setter = body(header, "inline void setRecoveryInterval(int seconds)")
    check(setter.index("config.setAutoSaveInterval(seconds)") <
          setter.index("notifyConfigChanged()"),
          "setting persistence precedes native config notification")
    check('SIGNAL(configChanged()), SLOT(slotConfigChanged())' in native and
          "d->autoSaveDelay = cfg.autoSaveInterval();" in body(native, "void KisDocument::slotConfigChanged()") and
          "setNormalAutoSaveInterval();" in body(native, "void KisDocument::slotConfigChanged()"),
          "already-open documents connect to notification and reload/restart their native delay")
    check("nativeFormatMimeType(), KritaUtils::SaveIsExporting | KritaUtils::SaveInAutosaveMode" in native,
          "native autosave route retains full KRA export and autosave mode")
    check("setAutoSaveActive" not in header and "setAutoSaveDelay" not in header,
          "component does not bypass per-document autosave state or cached native delay")
    check(not re.search(r"\b(?:save|saveAs|exportDocument|removeAutoSaveFiles|setPath)\s*\(", header),
          "component does not overwrite documents or manipulate recovery files")
    check("std::numeric_limits<int>::max() / 1000" in header,
          "seconds editor bounds match the native signed-int millisecond timer")
    # Pin the upstream presentation edge we replace. In particular, the native
    # autosaving flag is not included in this document signal, and hiding the
    # status bar forces floating messages regardless of the config preference.
    check('SIGNAL(statusBarMessage(QString,int))' in native_view and
          'SLOT(slotSavingStatusMessage(QString,int))' in native_view and
          'sb->isHidden()' in body(native_view, "void KisView::slotSavingStatusMessage("),
          "native source still has the two-argument hidden-statusbar popup route")
    routine = body(header, "inline bool routineRecoveryMessage(")
    expected_routine_messages = {
        "Autosaving... %1", "Finished autosaving %1",
        "Autosaving postponed: document is busy...",
    }
    check(set(re.findall(r'i18n\("([^"\n]+)"', routine)) == expected_routine_messages and
          all(message in native for message in expected_routine_messages),
          "recovery whitelist matches only the three native localized routine messages")
    check('text.startsWith(pattern.left(pos))' in routine and
          'text.endsWith(pattern.mid(pos + marker.size()))' in routine and
          'pattern.indexOf(marker)' in routine,
          "localized path substitution checks both prefix and suffix, not arbitrary autosave substrings")
    presenter = body(header, "    explicit ViewPresentation(")
    check('QObject::disconnect(document, SIGNAL(statusBarMessage(QString,int)),' in presenter and
          'view, SLOT(slotSavingStatusMessage(QString,int)))' in presenter and
          '!isSkritaView() || !routineRecoveryMessage(text)' in presenter and
          'm_view->slotSavingStatusMessage(text, timeout)' in presenter,
          "only this view's presenter is replaced; errors, manual saves and unknown messages are forwarded")
    check('blockSignals' not in header and 'setShowFloatingMessage' not in header and
          'setForceShow' not in header and 'setModified(' not in header,
          "presentation neither globally hides messages nor changes document dirty state")
    title = body(header, "inline QString documentTitle(")
    check(all(token in title for token in (
        'path().isEmpty()', 'Untitled — Unsaved', 'isModified()', ' — Modified',
        'isRecovered()', ' — Recovered', 'isReadWrite()', ' — Read-only')) and
        'caption()' not in title,
        "title distinguishes never-saved, modified, recovered and read-only states without native Not Saved caption")
    tooltip = body(header, "inline QString documentToolTip(")
    check('isAutoSaveActive()' in tooltip and 'autoSaveInterval()' in tooltip and
          'Recovery does not replace Save.' in tooltip and 'Timed recovery copies are off.' in tooltip,
          "passive recovery explanation respects interval and per-document enablement")
    check('job.flags & KritaUtils::SaveInAutosaveMode' in presenter and
          'status.isOk()' in presenter and 'Newer edits may still be pending.' in presenter,
          "recovery feedback comes from real job completion without claiming all edits are protected")
    check('sigViewAdded' in workspace and 'KisPart::instance()->views()' in workspace and
          'view->mainWindow() == m_window' in workspace and
          'FindDirectChildrenOnly' in body(header, 'inline void installViewPresentation('),
          "Skrita installs once per view, covers existing and future views, and scopes by window")
    check(all(signal in workspace and signal in presenter for signal in (
        'sigPathChanged', 'sigReadWriteChanged', 'sigRecoveredChanged', 'sigSavingFinished',
        'sigCompleteBackgroundSaving', 'windowTitleChanged')) and
        'SkritaDocumentTools::documentTitle(doc)' in workspace and
        'm_view->setWindowTitle(title)' in header and 'subWindow->setWindowTitle(title)' in header,
        "toolbar, main window, views and subwindows refresh through title/save/recovery hooks")
    check('Native TabBarFilter' in workspace and 'tab->tabText(index)' in workspace and
          'QToolTip::showText' in workspace,
          "MDI tab tooltip bypasses the native caption source and follows displayed/reordered tabs")
    problem = body(header, "inline QString paintLayerProblem(")
    check(all(token in problem for token in (
        "dynamic_cast<KisPaintLayer *>", "isEditable(false)", "alphaLocked()",
        "channelLockFlags().count(false)", "isAnimated()", "childCount()")),
        "paint-layer eligibility guards type, ancestor locks, channel locks, animation and masks")
    collect = body(header, "inline void collectCanvasLayers(")
    check("node == background" in collect and "collectCanvasLayers(node, background, plan)" in collect and
          "paintLayerProblem(node)" in collect and "if (!plan.problem.isEmpty()) return;" in collect,
          "canvas plan preserves explicit background and rejects unsupported nested nodes")
    check("defaultProjectionColor" not in header and "setDefaultProjectionColor" not in header and
          not re.search(r"\b(?:resizeImage|cropImage|removeNode)\s*\(", header) and
          not re.search(r"\b(?:node|layer|image)->(?:setVisible|setName)\s*\(", header),
          "clearing does not change canvas background, dimensions, node structure or metadata")
    clear = body(header, "    void clear(bool wholeCanvas)")
    check("Cancel)->setDefault(true)" in clear and "result != QDialog::Accepted" in clear,
          "clear confirmation defaults to Cancel and gates mutation on explicit acceptance")
    check(all(token in clear for token in (
        "m_view->document() != document.data()", "m_view->image().data() != image.data()",
        "m_view->activeNode() != active", "documentProblem()", "KisImageReadOnlyBarrierLock",
        "plan.layers != confirmedPlan.layers")),
        "accepted clear revalidates document identity, eligibility, target set and image barrier")
    check("KisProcessingApplicator applicator(image, plan.layers" in clear and
          "KisStrokeJobData::EXCLUSIVE" in clear and "applicator.end()" in clear,
          "clear is queued through native scheduler with explicit target updates and undo grouping")
    redo = body(header, "    void redo() override")
    check(all(token in redo for token in (
        "KisTransaction transaction(device)", "device->clear()", "setOpacity(quint8(0))",
        "device->setDefaultPixel(transparent)", "transaction.endAndTake()",
        "m_transactions.back()->redo()")),
        "clear transaction includes whole-device pixels/default pixel and primes first redo")
    check("rbegin()" in body(header, "    void undo() override") and
          "transaction->redo()" in redo,
          "undo reverses transaction order and redo uses the recorded native transactions")

    declarations = {
        "libs/ui/kis_config.h": ("KRITAUI_EXPORT KisConfig", "setAutoSaveInterval", "autoSaveInterval", "undoEnabled"),
        "libs/ui/KisDocument.h": ("KRITAUI_EXPORT KisDocument", "isReadWrite", "isSaving", "isAutoSaveActive", "sigCompleteBackgroundSaving"),
        "libs/ui/KisView.h": ("KRITAUI_EXPORT KisView", "slotSavingStatusMessage", "mainWindow() const"),
        "libs/ui/KisViewManager.h": ("KRITAUI_EXPORT KisViewManager", "KisDocument *document()", "KisImageWSP image()", "KisNodeSP activeNode()"),
        "libs/global/kis_config_notifier.h": ("KRITAGLOBAL_EXPORT KisConfigNotifier", "notifyConfigChanged"),
        "libs/image/kis_processing_applicator.h": ("KRITAIMAGE_EXPORT KisProcessingApplicator", "applyCommand", "void end()"),
        "libs/image/kis_transaction_data.h": ("KRITAIMAGE_EXPORT KisTransactionData", "endTransaction", "void redo()", "void undo()"),
        "libs/image/kis_paint_device.h": ("KRITAIMAGE_EXPORT KisPaintDevice", "void clear()", "setDefaultPixel", "defaultPixel()"),
        "libs/image/kis_base_node.h": ("KRITAIMAGE_EXPORT KisBaseNode", "isEditable", "isAnimated"),
        "libs/image/kis_paint_layer.h": ("KRITAIMAGE_EXPORT KisPaintLayer", "alphaLocked", "channelLockFlags"),
        "libs/image/kis_image.h": ("KRITAIMAGE_EXPORT KisImage", "tryBarrierLock", "isIdle", "root()"),
    }
    for path, tokens in declarations.items():
        source = (root / path).read_text()
        check(all(token in source for token in tokens), "exported API declarations: " + path)
    check("KisDocument::isSaving() const" in native and "isInSaving()" not in header,
          "saving guard uses an implemented API, not the undeclared-definition isInSaving API")

    if args.ui_library:
        result = subprocess.run(["nm", "-D", "-C", "--defined-only", str(args.ui_library)],
                                text=True, capture_output=True, check=True)
        for symbol in (
            "KisConfig::setAutoSaveInterval(int) const", "KisConfig::autoSaveInterval(bool) const",
            "KisConfig::undoEnabled(bool) const", "KisDocument::isReadWrite() const",
            "KisDocument::isSaving() const", "KisDocument::isAutoSaveActive()",
            "KisView::slotSavingStatusMessage(QString const&, int, bool)",
            "KisView::mainWindow() const", "KisViewManager::document() const",
            "KisViewManager::image() const", "KisViewManager::activeNode()",
        ):
            check(symbol in result.stdout, "existing native UI library exports " + symbol)

    print(f"Static contract audit: {checks - len(failures)}/{checks} passed. Runtime/build checks remain pending.")
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
