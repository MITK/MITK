/*============================================================================

The Medical Imaging Interaction Toolkit (MITK)

Copyright (c) German Cancer Research Center (DKFZ)
All rights reserved.

Use of this source code is governed by a 3-clause BSD license that can be
found in the LICENSE file.

============================================================================*/

#include "qthandlenewappinstance.h"

#include "qtsingleapplication.h"

#include <QDataStream>
#include <QIODevice>

bool handleNewAppInstance(QtSingleApplication *singleApp, int argc, char **argv, const QString &newInstanceArg)
{
  if (!singleApp->isRunning())
  {
    return false;
  }

  QStringList args;
  bool newInstance = false;
  for (int i = 1; i < argc; ++i)
  {
    args << argv[i];
    if (args.back().endsWith(newInstanceArg))
    {
      newInstance = true;
    }
  }

  if (newInstance)
  {
    return true;
  }

  QByteArray ba;
  QDataStream msg(&ba, QIODevice::WriteOnly);
  msg << QString("$cmdLineArgs"); // This message contains command line arguments
  msg << args;
  if (singleApp->sendMessage(ba))
  {
    exit(EXIT_SUCCESS);
  }
  else
  {
    qCritical("The running application seems to be frozen.");
    exit(EXIT_FAILURE);
  }
}
