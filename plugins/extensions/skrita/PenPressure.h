// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QProgressBar>
#include <QTabletEvent>
#include <QVBoxLayout>
#include <KLocalizedString>
#include <kis_config.h>
#include <kis_config_notifier.h>
#include <kis_cubic_curve.h>

namespace Skrita {
class PressurePad final : public QLabel
{
public:
    PressurePad(QProgressBar *input, QProgressBar *output, QWidget *parent)
        : QLabel(parent), m_input(input), m_output(output)
    {
        setObjectName(QStringLiteral("skrita_pressure_pad"));
        setFrameStyle(QFrame::StyledPanel | QFrame::Sunken);
        setAlignment(Qt::AlignCenter);
        setMinimumSize(340, 128);
        setText(i18n("Press here with the pen"));
        setAttribute(Qt::WA_TabletTracking);
    }

    void setCurve(const QString &curve)
    {
        m_curve = KisCubicCurve(curve);
        updateLevels();
    }

protected:
    void tabletEvent(QTabletEvent *event) override
    {
        event->accept();
        if (event->type() == QEvent::TabletPress) {
            m_peak = 0;
            m_pressed = true;
        }
        if (!m_pressed) return;
        m_level = qBound(0.0, event->pressure(), 1.0);
        m_peak = qMax(m_peak, m_level);
        if (event->type() == QEvent::TabletRelease) {
            m_pressed = false;
            m_level = m_peak;
        }
        updateLevels();
    }

private:
    void updateLevels()
    {
        m_input->setValue(qRound(100 * m_level));
        m_output->setValue(qRound(100 * m_curve.value(m_level)));
        if (m_pressed || m_peak >= 0)
            setText(m_pressed ? i18n("Pen in contact") : i18n("Peak pressure · press again to retest"));
    }

    QProgressBar *m_input;
    QProgressBar *m_output;
    KisCubicCurve m_curve;
    qreal m_level = 0;
    qreal m_peak = -1;
    bool m_pressed = false;
};

inline void configurePenPressure(QWidget *parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(i18n("Pen pressure"));
    auto layout = new QVBoxLayout(&dialog);
    auto response = new QComboBox(&dialog);
    response->setAccessibleName(i18n("Pressure response"));
    response->setMinimumHeight(40);
    KisConfig config(true);
    const QString current = config.pressureTabletCurve();
    response->addItem(i18n("Standard"), config.pressureTabletCurve(true));
    response->addItem(i18n("Light touch"), QStringLiteral("0,0;0.25,0.43;0.5,0.72;1,1;"));
    response->addItem(i18n("Very light touch"), QStringLiteral("0,0;0.25,0.6;0.5,0.85;1,1;"));
    if (response->findData(current) < 0) response->addItem(i18n("Current custom curve"), current);
    response->setCurrentIndex(response->findData(current));
    layout->addWidget(response);
    auto input = new QProgressBar(&dialog);
    auto output = new QProgressBar(&dialog);
    auto pad = new PressurePad(input, output, &dialog);
    layout->addWidget(pad);
    input->setAccessibleName(i18n("Pen input"));
    output->setAccessibleName(i18n("Brush pressure"));
    for (auto bar : {input, output}) {
        layout->addWidget(new QLabel(bar->accessibleName(), &dialog));
        layout->addWidget(bar);
    }
    QObject::connect(response, &QComboBox::currentTextChanged, pad, [=] {
        pad->setCurve(response->currentData().toString());
    });
    pad->setCurve(current);
    layout->addWidget(new QLabel(i18n("Applies to all pressure-sensitive brushes in Skrita."), &dialog));
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    const QString selected = response->currentData().toString();
    if (selected != current) {
        KisConfig(false).setPressureTabletCurve(selected);
        KisConfigNotifier::instance()->notifyConfigChanged();
    }
}
}
