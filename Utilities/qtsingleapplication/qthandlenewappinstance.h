/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#ifndef QTHANDLENEWAPPINSTANCE_H
#define QTHANDLENEWAPPINSTANCE_H

#include <QString>

class QtSingleApplication;

/**
 * Hands the command-line arguments over to an already running instance of the
 * application and exits the process, unless the arguments contain
 * newInstanceArg.
 *
 * @return true if this process runs next to an already running instance,
 *         false if it is the only one.
 */
bool handleNewAppInstance(QtSingleApplication *singleApp, int argc, char **argv, const QString &newInstanceArg);

#endif // QTHANDLENEWAPPINSTANCE_H
