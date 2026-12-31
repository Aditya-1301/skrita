// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QWidget>
#include <QPainter>
#include <QPainterPath>
#include <QIcon>
#include <QPalette>
#include <QLinearGradient>

// Original geometric artwork shared by the compact Skrita palettes.
// All dimensions are Qt logical pixels; Qt handles display scaling.
namespace SkritaVisual {
enum Symbol { Grip, Close, Up, Down, Add, Remove, Duplicate, Rename, Eye, More, Brush, Layers, Colour, Controls, Undo, Navigate };
inline void draw(QPainter &p, Symbol symbol, QRectF bounds, QColor ink = QColor("#585b5d")) {
    p.save(); p.translate(bounds.center()); p.scale(bounds.width()/24., bounds.height()/24.);
    p.setPen(QPen(ink,1.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin)); p.setBrush(Qt::NoBrush);
    switch (symbol) {
    case Grip: for(int y=-4;y<=4;y+=4) { p.drawPoint(QPointF(-3,y));p.drawPoint(QPointF(3,y)); } break;
    case Close: p.drawLine(-5,-5,5,5);p.drawLine(5,-5,-5,5);break;
    case Up: case Down: { const int d=symbol==Up?-1:1;p.drawLine(-6,-2*d,0,4*d);p.drawLine(0,4*d,6,-2*d);break; }
    case Add: p.drawLine(-7,0,7,0);p.drawLine(0,-7,0,7);break;
    case Remove: p.drawLine(-7,0,7,0);break;
    case Duplicate: p.drawRoundedRect(QRectF(-3,-3,10,11),1,1);p.drawPolyline(QPolygonF(QVector<QPointF>{QPointF(-6,4),QPointF(-7,4),QPointF(-7,-7),QPointF(3,-7),QPointF(3,-5)}));break;
    case Rename: case Brush: {
        QPainterPath path;path.moveTo(-5,7);path.lineTo(-3,0);path.lineTo(4,-8);path.lineTo(8,-4);path.lineTo(0,4);path.closeSubpath();p.drawPath(path);p.drawLine(-3,0,0,4);break;
    }
    case Eye: { QPainterPath path;path.moveTo(-9,0);path.quadTo(0,-11,9,0);path.quadTo(0,11,-9,0);p.drawPath(path);p.drawEllipse(QPointF(),3,3);break; }
    case More: p.drawLine(-7,-5,7,-5);p.drawLine(-7,0,7,0);p.drawLine(-7,5,7,5);break;
    case Layers: { for(int y=-4;y<=4;y+=4) {p.drawPolyline(QPolygonF(QVector<QPointF>{QPointF(-9,y),QPointF(0,y+4),QPointF(9,y),QPointF(0,y-4),QPointF(-9,y)}));}break; }
    case Colour: p.drawEllipse(QPointF(),8,8);p.drawEllipse(QPointF(),3,3);p.drawLine(0,-8,0,-3);p.drawLine(7,4,3,1);p.drawLine(-7,4,-3,1);break;
    case Controls: p.drawLine(-8,-4,8,-4);p.drawLine(-8,5,8,5);p.setBrush(QColor("#f0f0ef"));p.drawEllipse(QPointF(-3,-4),2.5,2.5);p.drawEllipse(QPointF(4,5),2.5,2.5);break;
    case Undo: p.drawArc(QRectF(-7,-5,14,13),-15*16,240*16);p.drawPolyline(QPolygonF(QVector<QPointF>{QPointF(-8,-7),QPointF(-8,0),QPointF(-1,0)}));break;
    case Navigate: p.drawEllipse(QPointF(),7,7);p.drawLine(-11,0,-4,0);p.drawLine(4,0,11,0);p.drawLine(0,-11,0,-4);p.drawLine(0,4,0,11);break;
    }
    p.restore();
}
inline QIcon icon(Symbol symbol) {
    QIcon result;
    for(int scale : {1,2,3}) {
        QPixmap pm(24*scale,24*scale);pm.setDevicePixelRatio(scale);pm.fill(Qt::transparent);
        QPainter p(&pm);p.setRenderHint(QPainter::Antialiasing);draw(p,symbol,QRectF(0,0,24,24));p.end();result.addPixmap(pm);
    }
    return result;
}
inline void apply(QWidget *widget) {
    QPalette pal=widget->palette();
    pal.setColor(QPalette::Window,QColor("#ededec"));pal.setColor(QPalette::WindowText,QColor("#45484a"));
    pal.setColor(QPalette::Base,QColor("#f7f7f6"));pal.setColor(QPalette::AlternateBase,QColor("#eeeeed"));
    pal.setColor(QPalette::Text,QColor("#45484a"));pal.setColor(QPalette::Button,QColor("#ededec"));pal.setColor(QPalette::ButtonText,QColor("#45484a"));
    pal.setColor(QPalette::Highlight,QColor("#d3e3ed"));pal.setColor(QPalette::HighlightedText,QColor("#303a40"));widget->setPalette(pal);
    widget->setStyleSheet(QStringLiteral(
        "QToolButton,QPushButton { color:#45484a;background:transparent;border:1px solid transparent;border-radius:4px;padding:0px; }"
        "QToolButton:hover,QPushButton:hover { background:#dedfdf;border-color:#b9bcbc; }"
        "QToolButton:pressed,QPushButton:pressed,QToolButton:checked { background:#d3e3ed;border-color:#7894a7; }"
        "QToolButton:focus,QPushButton:focus { border:1px dotted #566f80; }"
        "QLabel,QCheckBox { color:#45484a;background:transparent; }"
        "QTreeView { color:#45484a;background:#f6f6f5;border:0;outline:0;selection-background-color:#d3e3ed;selection-color:#303a40; }"
        "QTreeView::item { border-bottom:1px solid #dedfdf; }"
        "QTreeView::item:selected { border:1px solid #8da5b6;background:#d3e3ed; }"
        "QLineEdit,QSpinBox,QDoubleSpinBox { color:#45484a;background:#f7f7f6;border:1px solid #b8bbbb;border-radius:3px;padding:3px; }"
        "QScrollArea { background:transparent;border:0; }"));
}
inline void puck(QPainter &p, QRectF outer, bool focus=false) {
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);p.setBrush(QColor(0,0,0,18));p.drawEllipse(outer.translated(1,2));
    QLinearGradient gradient(outer.topLeft(),outer.bottomRight());gradient.setColorAt(0,QColor("#fafaf9"));gradient.setColorAt(1,QColor("#d8d9d8"));
    p.setPen(QPen(focus?QColor("#7f9db0"):QColor("#a7aaaa"),1));p.setBrush(gradient);p.drawEllipse(outer);
}
inline void panel(QPainter &p, QRectF bounds) {
    QLinearGradient gradient(bounds.topLeft(),bounds.topRight());gradient.setColorAt(0,QColor("#e5e6e5"));gradient.setColorAt(.5,QColor("#f3f3f2"));gradient.setColorAt(1,QColor("#e7e8e7"));
    p.setPen(QColor("#b4b7b7"));p.setBrush(gradient);p.drawRoundedRect(bounds.adjusted(.5,.5,-.5,-.5),4,4);
}
}
