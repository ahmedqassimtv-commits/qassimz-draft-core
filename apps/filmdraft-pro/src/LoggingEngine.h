// A stand-in engine that only prints the commands it receives.
// Use it to wire the interface first, then replace it with your real engine.
#pragma once

#include "FilmDraftEngine.h"
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>

class LoggingEngine final : public FilmDraftEngine
{
    Q_OBJECT
public:
    using FilmDraftEngine::FilmDraftEngine;

    Q_INVOKABLE void execute(const QString &id, const QVariantMap &args) override
    {
        const auto json = QJsonDocument(QJsonObject::fromVariantMap(args)).toJson(QJsonDocument::Compact);
        qInfo().noquote() << "engine:" << id << json;
    }
};
