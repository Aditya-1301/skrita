#!/usr/bin/env python3
"""Compile real palette and BrushPuck routing in a disposable Qt-only harness.
Run with Qt5Widgets development files: python3 test-palette-input.py [repo-root].
No Krita build, installed files, display server, or configuration is used.
"""
import pathlib, subprocess, sys, tempfile
root = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[2]
source = (root / 'plugins/extensions/skrita/brushes/SkritaBrushPalette.cpp').read_text()
implementation = source[source.index('QPoint tabletPosition('):source.index('\nclass CurrentBrushIndicator :')]
puck_source = (root / 'plugins/extensions/skrita/brushpuck/BrushPuck.cpp').read_text()
puck_filter = puck_source[puck_source.index('    bool eventFilter('):puck_source.index('    void keyPressEvent(')]
# Only the routing methods are production code; resource/editor operations are spies.
puck = r'''
class RoutingPuck : public QWidget {
public:
 using QWidget::QWidget;
 bool pressed=false, cancelledTail=false, tablet=false, suppressMouse=false;
 qint64 pointer=0; QPointer<QWidget> editor; int begins=0, finishes=0;
 void cancel(){pressed=false;cancelledTail=true;}
 bool editable(){return true;}
 void values(double,double){}
 void drag(QPointF){}
 bool begin(QPointF,bool pen,qint64 id,bool){++begins;pressed=true;tablet=pen;pointer=id;return true;}
 void finish(){++finishes;pressed=false;}
''' + puck_filter + '\n};\n'
harness = r'''
#include <QApplication>
#include <QAction>
#include <QToolButton>
#include <QWindow>
#include <QMouseEvent>
#include <QTabletEvent>
#include <QKeyEvent>
#include <QPointer>
#include <QPainter>
#include <QTimer>
#include <QDoubleSpinBox>
#include <functional>
#include <iostream>
'''+ implementation + puck + r'''
int main(int argc, char **argv) {
 QApplication app(argc, argv); QWidget host; host.resize(500,300); ReleaseButton b(&host); b.resize(80,80); QWidget other(&host); other.move(200,0); other.resize(80,80); host.show(); app.processEvents();
 int failures=0, clicks=0, rollbacks=0;
 QObject::connect(&b,&QToolButton::clicked,[&]{++clicks;});
 b.moveFinished=[&](bool committed){if(!committed)++rollbacks;};
 auto check=[&](bool ok,const char *name){std::cout<<(ok?"PASS ":"FAIL ")<<name<<std::endl;failures+=!ok;};
 auto mouse=[&](QObject *target,QEvent::Type type,Qt::MouseEventSource source=Qt::MouseEventNotSynthesized){QPoint p=b.mapToGlobal(QPoint(20,20)); QMouseEvent e(type,QPointF(20,20),QPointF(20,20),QPointF(p),type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier,source);QApplication::sendEvent(target,&e);};
 auto press=[&]{mouse(&b,QEvent::MouseButtonPress);}; auto release=[&]{mouse(&other,QEvent::MouseButtonRelease);};
 press(); release(); check(clicks==1,"release routed to sibling activates exactly once");
 mouse(&b,QEvent::MouseButtonRelease);check(clicks==1,"unowned crossing stroke release does not activate");
 press();QEvent ungrab(QEvent::UngrabMouse);QApplication::sendEvent(&other,&ungrab);release();check(clicks==2,"unrelated widget ungrab does not cancel owner");
 int beforeClicks=clicks;int before=rollbacks;press();QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(&b,&escape);release();check(rollbacks==before+1,"Escape rollback callback occurs exactly once");check(clicks==beforeClicks,"Escape tail does not activate");
 before=clicks;press();QEvent touch(QEvent::TouchCancel);QApplication::sendEvent(&b,&touch);release();check(clicks==before,"TouchCancel cancels owned mouse sequence");
 before=clicks;press();b.hide();release();b.show();check(clicks==before,"hide cancels and quarantines release");
 press();b.setEnabled(false);release();b.setEnabled(true);check(clicks==before,"disable cancels and quarantines release");
 press();QEvent deactivate(QEvent::ApplicationDeactivate);QApplication::sendEvent(&app,&deactivate);release();check(clicks==before,"application deactivation cancels sequence");
 press();release();check(clicks==before+1,"fresh press works after cancellation");
 // Tablet release is deliberately delivered to another overlay; synthetic mouse tail must not click.
 before=clicks;QPoint p=b.mapToGlobal(QPoint(20,20));
 QTabletEvent tp(QEvent::TabletPress,QPointF(20,20),QPointF(p),QTabletEvent::Stylus,QTabletEvent::Pen,1,0,0,0,0,0,Qt::NoModifier,42,Qt::LeftButton,Qt::LeftButton);
 QApplication::sendEvent(&b,&tp);
 QTabletEvent tr(QEvent::TabletRelease,QPointF(20,20),QPointF(p),QTabletEvent::Stylus,QTabletEvent::Pen,0,0,0,0,0,0,Qt::NoModifier,42,Qt::LeftButton,Qt::NoButton);
 QApplication::sendEvent(&other,&tr);mouse(&b,QEvent::MouseButtonPress,Qt::MouseEventSynthesizedByQt);mouse(&b,QEvent::MouseButtonRelease,Qt::MouseEventSynthesizedByQt);check(clicks==before+1,"tablet sibling release and synthetic mouse produce one action");

 // Window delivery precedes QWidget dispatch. The application filter must
 // leave the first pass to Qt so it can clear its own tablet target.
 QObject preDispatch;
 before=clicks;
 QApplication::sendEvent(&b,&tp);
 QApplication::sendEvent(&preDispatch,&tr);
 check(b.isDown() && clicks==before,"palette waits for widget-level tablet release");
 QApplication::sendEvent(&other,&tr);
 check(!b.isDown() && clicks==before+1,"palette finishes exactly once after Qt dispatch");

 for(bool puckFirst : {false,true}) {
  RoutingPuck puck(&host);puck.move(200,0);puck.resize(80,80);puck.show();
  qApp->removeEventFilter(&b);
  if(puckFirst){qApp->installEventFilter(&puck);qApp->installEventFilter(&b);}
  else {qApp->installEventFilter(&b);qApp->installEventFilter(&puck);}
  std::cout<<"ORDER "<<(puckFirst?"puck then palette":"palette then puck")<<std::endl;
  before=clicks;press();mouse(&puck,QEvent::MouseButtonRelease);
  check(clicks==before+1 && !b.isDown(),"stationary release targeted at puck reaches palette");
  int commits=0, previews=0; b.movePreview=[&](QPoint){++previews;};
  b.moveFinished=[&](bool committed){if(committed)++commits;else ++rollbacks;};
  press();QPoint far=b.mapToGlobal(QPoint(120,20));
  QMouseEvent move(QEvent::MouseMove,QPointF(20,20),QPointF(20,20),QPointF(far),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
  QApplication::sendEvent(&puck,&move);mouse(&puck,QEvent::MouseButtonRelease);
  check(previews>0 && commits==1 && !b.isDown(),"drag through puck completes once");
  before=rollbacks;press();QApplication::sendEvent(&b,&escape);mouse(&puck,QEvent::MouseButtonRelease);
  check(rollbacks==before+1 && !b.isDown(),"cancelled release over puck clears palette ownership once");
  before=clicks;press();release();check(clicks==before+1,"next palette click works after puck cancellation tail");
  before=clicks;QApplication::sendEvent(&b,&tp);QApplication::sendEvent(&puck,&tr);
  mouse(&puck,QEvent::MouseButtonPress,Qt::MouseEventSynthesizedByQt);mouse(&puck,QEvent::MouseButtonRelease,Qt::MouseEventSynthesizedByQt);
  check(clicks==before+1 && !b.isDown(),"tablet release over puck and synthetic tail activate once");
  QApplication::sendEvent(&b,&tp);QApplication::sendEvent(&b,&escape);QApplication::sendEvent(&puck,&tr);
  before=clicks;press();release();check(clicks==before+1,"next click works after cancelled tablet puck tail");
  check(puck.begins==0 && puck.finishes==0,"foreign sequences never begin puck adjustment");
  QApplication::sendEvent(&puck,&tp);
  QApplication::sendEvent(&preDispatch,&tr);
  check(puck.pressed && !puck.finishes,"puck waits for widget-level tablet release");
  QApplication::sendEvent(&other,&tr);
  check(!puck.pressed && puck.finishes==1,"puck completes once after Qt dispatch");
  qApp->removeEventFilter(&puck);b.movePreview={};b.moveFinished=[&](bool committed){if(!committed)++rollbacks;};
 }
 // Route through QWidgetWindow, not just directly to the expected recipient.
 struct Canvas : QWidget {
  using QWidget::QWidget;
  int presses=0, releases=0;
  void tabletEvent(QTabletEvent *e) override {
   presses+=e->type()==QEvent::TabletPress;
   releases+=e->type()==QEvent::TabletRelease;
   e->accept();
  }
 } canvas(&host);
 canvas.setGeometry(310,0,90,90);canvas.show();
 auto tap=[&](QWidget *w) {
  QPoint local=w->mapTo(&host,QPoint(22,22));
  for (bool down : {true,false}) {
   QTabletEvent ev(down?QEvent::TabletPress:QEvent::TabletRelease,local,host.mapToGlobal(local),
      QTabletEvent::Stylus,QTabletEvent::Pen,down?.1:0,0,0,0,0,0,Qt::NoModifier,73,
      Qt::LeftButton,down?Qt::LeftButton:Qt::NoButton);
   QApplication::sendEvent(host.windowHandle(),&ev);
  }
 };
 before=clicks;
 for (int i=0;i<5;++i) {tap(&b);tap(&canvas);}
 check(clicks==before+5,"five pen taps on palette trigger five actions");
 check(canvas.presses==5 && canvas.releases==5,"canvas receives five complete taps after palette");
 QToolButton standard(&host);
 standard.setGeometry(110,0,70,70);standard.show();
 int nativeClicks=0;
 QObject::connect(&standard,&QToolButton::clicked,[&]{++nativeClicks;});
 tap(&b);
 mouse(&standard,QEvent::MouseButtonPress,Qt::MouseEventSynthesizedByQt);
 mouse(&standard,QEvent::MouseButtonRelease,Qt::MouseEventSynthesizedByQt);
 check(nativeClicks==0,"pen tail cannot click another control");
 tap(&standard);
 mouse(&standard,QEvent::MouseButtonPress,Qt::MouseEventSynthesizedByQt);
 mouse(&standard,QEvent::MouseButtonRelease,Qt::MouseEventSynthesizedByQt);
 check(nativeClicks==1,"fresh pen tap can activate a standard button immediately");
 return failures?1:0;
}
'''
with tempfile.TemporaryDirectory(prefix='skrita-input-') as temp:
    cpp=pathlib.Path(temp)/'input.cpp'; cpp.write_text(harness)
    flags=subprocess.check_output(['pkg-config','--cflags','--libs','Qt5Widgets'],text=True).split()
    binary=pathlib.Path(temp)/'input'
    subprocess.run(['c++','-std=c++17','-fPIC',str(cpp),'-o',str(binary),*flags],check=True)
    import os
    env=dict(os.environ,QT_QPA_PLATFORM='offscreen',XDG_CONFIG_HOME=temp, XDG_CACHE_HOME=temp)
    sys.exit(subprocess.run([str(binary)],env=env).returncode)
