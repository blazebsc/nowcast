// local_api::Server — the original runs a small cpp-httplib server on
// 127.0.0.1 in a port range, saves the port to port.txt, and uses it for
// single-instance handling ("/_internal/show_on_launch") and status queries.
// Same library (vendored), same endpoints.
#pragma once

#include "settings.h"
#include <httplib.h>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QString>
#include <thread>
#include <atomic>
#include <functional>

Q_DECLARE_LOGGING_CATEGORY(logApp)

namespace local_api {

inline QString port_file_path() { return settings::config_dir() + "/port.txt"; }

class Server {
public:
    using OpenSettingsFn = std::function<void()>;
    using StatusFn = std::function<QJsonObject()>;

    Server(OpenSettingsFn open_settings, StatusFn status)
        : open_settings_(std::move(open_settings)), status_(std::move(status)) {
        server_.Get("/ping", [](const httplib::Request&, httplib::Response& res) {
            res.set_content(brand::kSlug, "text/plain");
        });
        server_.Get("/_internal/show_on_launch", [this](const httplib::Request&, httplib::Response& res) {
            QJsonObject o;
            o["show_on_launch"] = true;
            res.set_content(QJsonDocument(o).toJson(QJsonDocument::Compact).constData(),
                            "application/json");
        });
        server_.Post("/_internal/open_settings", [this](const httplib::Request&, httplib::Response& res) {
            open_settings_();   // marshaled by the caller onto the UI thread
            res.status = 204;
        });
        server_.Get("/status", [this](const httplib::Request&, httplib::Response& res) {
            const QJsonObject o = status_();
            res.set_content(QJsonDocument(o).toJson(QJsonDocument::Compact).constData(),
                            "application/json");
        });
    }

    ~Server() { stop(); }

    bool start(int port_lo = 43900, int port_hi = 43960) {
        for (int port = port_lo; port <= port_hi; ++port) {
            if (server_.bind_to_port("127.0.0.1", port)) {
                thread_ = std::thread([this] { server_.listen_after_bind(); });
                QFile f(port_file_path());
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    f.write(QString::number(port).toUtf8());
                qCInfo(logApp) << "Local API: listening on port" << port;
                return true;
            }
        }
        qCWarning(logApp) << "Local API: Failed to bind to port in range"
                          << port_lo << "-" << port_hi;
        return false;
    }

    void stop() {
        if (!running()) return;
        server_.stop();
        if (thread_.joinable()) thread_.join();
        QFile::remove(port_file_path());
    }

    // ---- single-instance helpers (used before the server starts) ----
    static std::optional<int> existing_port() {
        QFile f(port_file_path());
        if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
        bool ok = false;
        int port = f.readAll().trimmed().toInt(&ok);
        return (ok && port > 0 && port < 65536) ? std::optional(port) : std::nullopt;
    }

    static bool ping_existing(int port) {
        httplib::Client cli("127.0.0.1", port);
        cli.set_connection_timeout(0, 300 * 1000); // 300ms
        auto res = cli.Get("/ping");
        return res && res->status == 200 &&
               res->body.find(brand::kSlug) != std::string::npos;
    }

    static void ask_existing_to_open_settings(int port) {
        httplib::Client cli("127.0.0.1", port);
        cli.set_connection_timeout(0, 500 * 1000);
        (void)cli.Post("/_internal/open_settings");
    }

private:
    bool running() const { return thread_.joinable(); }

    httplib::Server server_;
    std::thread thread_;
    OpenSettingsFn open_settings_;
    StatusFn status_;
};

} // namespace local_api
