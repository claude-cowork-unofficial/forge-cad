#include "Doc.h"
#include "MainWindow.h"
#include "Theme.h"

#include <QApplication>
#include <QFile>
#include <QSurfaceFormat>
#include <QTimer>

int runSelfTest(MainWindow* w, const QString& outDir);

int main(int argc, char** argv) {
#if defined(__linux__)
  // OpenCascade draws through GLX, so run on X11 (XWayland on Wayland desktops)
  if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "xcb");
#endif
  QSurfaceFormat fmt;
  fmt.setDepthBufferSize(24);
  fmt.setStencilBufferSize(8);
#ifdef __APPLE__
  fmt.setVersion(4, 1);
#else
  fmt.setVersion(3, 3);
#endif
  fmt.setProfile(QSurfaceFormat::CoreProfile);
  QSurfaceFormat::setDefaultFormat(fmt);

  QApplication app(argc, argv);
  app.setOrganizationName("ForgeCAD");
  app.setOrganizationDomain("forgecad.app");
  app.setApplicationName("Forge CAD");
  app.setApplicationVersion("0.3.0");
  Theme::apply();

  QString selftest, openPath;
  QStringList args = app.arguments();
  for (int i = 1; i < args.size(); i++) {
    if (args[i] == "--selftest" && i + 1 < args.size()) selftest = args[++i];
    else if (!args[i].startsWith("-")) openPath = args[i];
  }

  MainWindow w;
  w.show();
  if (!selftest.isEmpty()) {
    QTimer::singleShot(300, &w, [&]() { runSelfTest(&w, selftest); });
  } else if (!openPath.isEmpty()) {
    QTimer::singleShot(100, &w, [&]() {
      QFile f(openPath);
      QString err;
      if (f.open(QIODevice::ReadOnly) && App::I().loadProject(f.readAll(), &err)) w.toast("Opened " + openPath);
      else w.boot();
    });
  } else {
    QTimer::singleShot(100, &w, [&]() { w.boot(); });
  }
  return app.exec();
}
