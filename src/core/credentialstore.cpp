#include "core/credentialstore.h"

#include <QEventLoop>
#include <QUuid>
// Qt6Keychain 的 CMake 包只把 /usr/include 加进 include 路径(不是
// /usr/include/qt6keychain)，头文件必须带上子目录前缀，`#include
// <keychain.h>` 会找不到。
#include <qt6keychain/keychain.h>

const QString CredentialStore::kService = QStringLiteral("tatoterm");

CredentialStore::CredentialStore(QObject *parent) : QObject(parent) {}

QString CredentialStore::newCredentialRef()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

void CredentialStore::store(const QString &key, const QString &secret,
                             std::function<void(bool ok, QString errorString)> callback)
{
    auto *job = new QKeychain::WritePasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    job->setTextData(secret);
    connect(job, &QKeychain::Job::finished, this, [callback](QKeychain::Job *finishedJob) {
        if (callback)
            callback(finishedJob->error() == QKeychain::NoError, finishedJob->errorString());
    });
    job->start();
}

void CredentialStore::load(const QString &key, std::function<void(bool ok, QString secret)> callback)
{
    auto *job = new QKeychain::ReadPasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    connect(job, &QKeychain::Job::finished, this, [callback](QKeychain::Job *finishedJob) {
        auto *readJob = qobject_cast<QKeychain::ReadPasswordJob *>(finishedJob);
        const bool ok = readJob != nullptr && readJob->error() == QKeychain::NoError;
        if (callback)
            callback(ok, ok ? readJob->textData() : QString());
    });
    job->start();
}

QString CredentialStore::loadSync(const QString &key)
{
    QString result;
    QEventLoop loop;
    load(key, [&result, &loop](bool ok, QString secret) {
        if (ok)
            result = secret;
        loop.quit();
    });
    loop.exec();
    return result;
}

void CredentialStore::remove(const QString &key)
{
    auto *job = new QKeychain::DeletePasswordJob(kService, this);
    job->setAutoDelete(true);
    job->setKey(key);
    // fire-and-forget：删除失败(比如条目本来就不存在)不影响调用方，不需要回调。
    job->start();
}
