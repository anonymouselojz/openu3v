/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright (C) 2026 Joe Zou */
#include <QApplication>
#include "MainWindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName("U3V Camera Viewer");
    app.setApplicationVersion("1.0.0");

    MainWindow w;
    w.show();

    return app.exec();
}
