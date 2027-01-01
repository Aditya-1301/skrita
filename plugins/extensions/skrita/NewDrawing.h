// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QColorDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <KisDocument.h>
#include <KisMainWindow.h>
#include <KisPart.h>
#include <KoColor.h>
#include <KoColorSpaceRegistry.h>
#include <klocalizedstring.h>
#include <kis_config.h>
#include <kis_image.h>
#include <kis_node.h>

namespace Skrita {
inline void newDrawing(KisMainWindow *window)
{
    QSettings preferences(QSettings::IniFormat, QSettings::UserScope, "krita", "skrita-workspace");
    preferences.beginGroup("drawing");
    QDialog dialog(window);
    dialog.setWindowTitle(i18n("New drawing"));
    dialog.setObjectName(QStringLiteral("skrita_new_drawing"));
    dialog.setMinimumWidth(340);
    auto form = new QFormLayout(&dialog);
    form->setSpacing(12);
    const auto dimension = [&](const QString &key, const QString &label, int initial) {
        auto spin = new QSpinBox(&dialog);
        spin->setObjectName(QStringLiteral("skrita_new_") + key);
        spin->setRange(1, 100000);
        spin->setValue(preferences.value(key, initial).toInt());
        spin->setSuffix(i18n(" px"));
        spin->setMinimumHeight(38);
        spin->setKeyboardTracking(false);
        form->addRow(label, spin);
        return spin;
    };
    auto width = dimension("width", i18n("Width"), 1920);
    auto height = dimension("height", i18n("Height"), 1080);
    auto swap = new QPushButton(i18n("Swap width and height"), &dialog);
    QObject::connect(swap, &QPushButton::clicked, &dialog, [=] {
        const int original = width->value();
        width->setValue(height->value());
        height->setValue(original);
    });
    form->addRow(QString(), swap);

    QColor paper = preferences.value("paper", QColor(Qt::white)).value<QColor>();
    auto background = new QPushButton(&dialog);
    background->setObjectName(QStringLiteral("skrita_new_background"));
    background->setMinimumHeight(40);
    const auto refresh = [&] {
        QPixmap swatch(24, 24);
        swatch.fill(paper);
        background->setIcon(QIcon(swatch));
        background->setText(paper.alpha() == 0 ? i18n("Transparent") :
            i18n("%1  ·  %2%", paper.name().toUpper(), qRound(paper.alphaF() * 100)));
    };
    refresh();
    QObject::connect(background, &QPushButton::clicked, &dialog, [&] {
        const QColor selection = QColorDialog::getColor(paper, &dialog, i18n("Canvas colour"), QColorDialog::ShowAlphaChannel);
        if (selection.isValid()) {
            paper = selection;
            refresh();
        }
    });
    form->addRow(i18n("Background"), background);
    auto transparent = new QPushButton(i18n("Use transparent background"), &dialog);
    QObject::connect(transparent, &QPushButton::clicked, &dialog, [&] {
        paper.setAlpha(0);
        refresh();
    });
    form->addRow(QString(), transparent);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(i18n("Create"));
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;

    const int w = width->value(), h = height->value();
    if (qint64(w) * h > 100000000 &&
        QMessageBox::warning(window, i18n("Large canvas"),
            i18n("This drawing may use a lot of memory. Create it anyway?"),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
    const KoColorSpace *space = KoColorSpaceRegistry::instance()->rgb8();
    QScopedPointer<KisDocument> doc(KisPart::instance()->createDocument());
    if (!doc->newImage(i18n("Untitled"), w, h, space, KoColor(paper, space),
                       KisConfig::CANVAS_COLOR, 1, QString(), 300.0 / 72.0)) {
        QMessageBox::warning(window, i18n("New drawing"), i18n("Could not create this drawing."));
        return;
    }
    // The paper is the projection colour. Only the transparent paint layer is in the tree.
    if (auto layer = doc->image()->root()->firstChild()) layer->setName(i18n("Layer 1"));
    preferences.setValue("width", w);
    preferences.setValue("height", h);
    preferences.setValue("paper", paper);
    KisPart::instance()->addDocument(doc.data());
    window->showDocument(doc.take());
}
}
