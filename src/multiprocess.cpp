#include "multiprocess.h"
#include "utility.h"
#include <QLocalSocket>
#include <log.h>
#include <report.h>

static const char s_Key[]  = "bmo-7c0e5b52-61f4-4a0b-9d5e-2f5b0c0a9e11";
static const int s_Timeout = 5000;

// how long the other process may be busy with its own start before it reads a message
static const int s_ReadTimeout = 60000;

using MOBase::reportError;

MOMultiProcess::MOMultiProcess(bool allowMultiple, QObject* parent)
    : QObject(parent), m_Ephemeral(false), m_OwnsSM(false)
{
  m_SharedMem.setKey(s_Key);

  if (!m_SharedMem.create(1)) {
    if (m_SharedMem.error() == QSharedMemory::AlreadyExists) {
      if (!allowMultiple) {
        m_SharedMem.attach();
        m_Ephemeral = true;
      }
    }

    if ((m_SharedMem.error() != QSharedMemory::NoError) &&
        (m_SharedMem.error() != QSharedMemory::AlreadyExists)) {
      throw MOBase::MyException(tr("SHM error: %1").arg(m_SharedMem.errorString()));
    }
  } else {
    m_OwnsSM = true;
  }

  if (m_OwnsSM) {
    connect(&m_Server, SIGNAL(newConnection()), this, SLOT(receiveMessage()),
            Qt::QueuedConnection);
    // has to be called before listen
    //
    // only this user: a message can start programs, other accounts have no business here
    m_Server.setSocketOptions(QLocalServer::UserAccessOption);
    m_Server.listen(s_Key);
  }
}

void MOMultiProcess::sendMessage(const QString& message)
{
  if (m_OwnsSM) {
    // nobody there to receive the message
    return;
  }
  QLocalSocket socket(this);

  bool connected = false;
  for (int i = 0; i < 2 && !connected; ++i) {
    if (i > 0) {
      Sleep(250);
    }

    // other process may be just starting up
    // also for reading: only then waitForDisconnected() works
    socket.connectToServer(s_Key, QIODevice::ReadWrite);
    connected = socket.waitForConnected(s_Timeout);
  }

  if (!connected) {
    reportError(
        tr("failed to connect to running process: %1").arg(socket.errorString()));
    return;
  }

  socket.write(message.toUtf8());
  if (!socket.waitForBytesWritten(s_Timeout)) {
    if (socket.bytesToWrite()) {
      reportError(tr("failed to communicate with running process: %1")
                      .arg(socket.errorString()));
    }
  }

  // the receiver hangs up when it has read everything; hanging up here before that
  // loses the message
  if (!socket.waitForDisconnected(s_ReadTimeout)) {
    MOBase::log::error("the running process did not read the message");
    socket.disconnectFromServer();
  }
}

void MOMultiProcess::receiveMessage()
{
  QLocalSocket* socket = m_Server.nextPendingConnection();
  if (!socket) {
    return;
  }

  // waitForReadyRead() waits for more when everything is there already
  if (socket->bytesAvailable() <= 0 && !socket->waitForReadyRead(s_Timeout)) {
    // check if there are bytes available; if so, it probably means the data was
    // already received by the time waitForReadyRead() was called and the
    // connection has been closed
    const auto av = socket->bytesAvailable();

    if (av <= 0) {
      MOBase::log::error("failed to receive data from secondary process: {}",
                         socket->errorString());

      reportError(tr("failed to receive data from secondary process: %1")
                      .arg(socket->errorString()));
      return;
    }
  }

  QString message = QString::fromUtf8(socket->readAll().constData());
  emit messageSent(message);
  socket->disconnectFromServer();
}
