// SPDX-License-Identifier: GPL-3.0-or-later
#include "worker.h"
#include "json.h"

#include <fwupd.h>
#include <thread>

using namespace Arch;

namespace
{
std::string str(const char *text) { return text ? text : ""; }

struct Client {
    FwupdClient *client = fwupd_client_new();
    GError *error = nullptr;
    bool fine;
    Client()
    {
        fwupd_client_set_user_agent_for_package(client, "waldrich-store", APP_VERSION);
        fine = fwupd_client_connect(client, nullptr, &error);
    }
    ~Client()
    {
        g_clear_error(&error);
        g_object_unref(client);
    }
};

struct Found {
    FwupdDevice *device = nullptr;
    FwupdRelease *release = nullptr;
    ~Found()
    {
        g_clear_object(&device);
        g_clear_object(&release);
    }
};

std::string checksum(FwupdRelease *release)
{
    GPtrArray *all = fwupd_release_get_checksums(release);
    std::string best;
    for (guint i = 0; all && i < all->len; ++i)
        if (const std::string one = str(static_cast<const char *>(all->pdata[i])); one.size() > best.size())
            best = one;
    return best;
}

// The newest one that fits each device
template<typename F> void each(Client &fwupd, F &&f)
{
    GPtrArray *devices = fwupd.fine ? fwupd_client_get_devices(fwupd.client, nullptr, nullptr) : nullptr;
    for (guint i = 0; devices && i < devices->len; ++i) {
        auto *device = static_cast<FwupdDevice *>(devices->pdata[i]);
        if (!fwupd_device_has_flag(device, FWUPD_DEVICE_FLAG_UPDATABLE) || !fwupd_device_has_flag(device, FWUPD_DEVICE_FLAG_SUPPORTED))
            continue;
        GPtrArray *releases = fwupd_client_get_upgrades(fwupd.client, fwupd_device_get_id(device), nullptr, nullptr);
        if (releases && releases->len)
            f(device, static_cast<FwupdRelease *>(releases->pdata[0]));
        if (releases)
            g_ptr_array_unref(releases);
    }
    if (devices)
        g_ptr_array_unref(devices);
}

bool find(Client &fwupd, const std::string &device, const std::string &version, Found &out)
{
    each(fwupd, [&](FwupdDevice *one, FwupdRelease *release) {
        if (!out.device && device == str(fwupd_device_get_id(one)) && version == str(fwupd_release_get_version(release))) {
            out.device = static_cast<FwupdDevice *>(g_object_ref(one));
            out.release = static_cast<FwupdRelease *>(g_object_ref(release));
        }
    });
    return out.device;
}

std::string json(FwupdDevice *device, FwupdRelease *release)
{
    return Json::object({{"device", Json::text(str(fwupd_device_get_id(device)))}, {"name", Json::text(str(fwupd_device_get_name(device)))}, {"vendor", Json::text(str(fwupd_device_get_vendor(device)))}, {"old", Json::text(str(fwupd_device_get_version(device)))}, {"version", Json::text(str(fwupd_release_get_version(release)))}, {"text", Json::text(str(fwupd_release_get_summary(release)))}, {"notes", Json::text(str(fwupd_release_get_description(release)))}, {"download", Json::number(int64_t(fwupd_release_get_size(release)))},
        {"urgent", Json::yes(fwupd_release_get_urgency(release) >= FWUPD_RELEASE_URGENCY_HIGH)}, {"restart", Json::yes(fwupd_device_has_flag(device, FWUPD_DEVICE_FLAG_NEEDS_REBOOT))}, {"off", Json::yes(fwupd_device_has_flag(device, FWUPD_DEVICE_FLAG_NEEDS_SHUTDOWN))}, {"power", Json::yes(fwupd_device_has_flag(device, FWUPD_DEVICE_FLAG_REQUIRE_AC))}, {"encryption", Json::yes(fwupd_device_has_flag(device, FWUPD_DEVICE_FLAG_AFFECTS_FDE))}, {"minutes", Json::number((fwupd_release_get_install_duration(release) + 59) / 60)}});
}

Plan planned(Found &found)
{
    Plan out;
    Change change{"update", str(fwupd_device_get_id(found.device)), str(fwupd_release_get_version(found.release)), str(fwupd_device_get_version(found.device)), str(fwupd_release_get_remote_id(found.release)), checksum(found.release)};
    out.download = int64_t(fwupd_release_get_size(found.release));
    out.changes.push_back(change);
    out.digest = digestOf(out.changes);
    return out;
}
}

namespace Firmware
{
std::string updates(bool refresh)
{
    Client fwupd;
    std::vector<std::string> out;
    std::string problem = fwupd.error ? fwupd.error->message : "";
    if (refresh && fwupd.fine)
        if (GPtrArray *remotes = fwupd_client_get_remotes(fwupd.client, nullptr, nullptr)) {
            for (guint i = 0; i < remotes->len; ++i) {
                auto *one = static_cast<FwupdRemote *>(remotes->pdata[i]);
                GError *error = nullptr;
                if (fwupd_remote_has_flag(one, FWUPD_REMOTE_FLAG_ENABLED) && fwupd_remote_get_kind(one) == FWUPD_REMOTE_KIND_DOWNLOAD && fwupd_remote_get_age(one) > 24 * 3600 && !fwupd_client_refresh_remote(fwupd.client, one, FWUPD_CLIENT_DOWNLOAD_FLAG_NONE, nullptr, &error))
                    problem = error ? error->message : "";
                g_clear_error(&error);
            }
            g_ptr_array_unref(remotes);
        }
    each(fwupd, [&](FwupdDevice *device, FwupdRelease *release) { out.push_back(json(device, release)); });
    return Json::object({{"updates", Json::array(out)}, {"problem", Json::text(problem)}});
}

std::string plan(const std::string &device, const std::string &version)
{
    Client fwupd;
    Found found;
    if (!find(fwupd, device, version, found))
        return Json::object({{"changes", "[]"}, {"problems", Json::array({Json::object({{"code", Json::text("missing")}, {"items", Json::texts({device})}})})}});
    const Plan out = planned(found);
    return Json::object({{"changes", Json::array({json(found.device, found.release)})}, {"problems", "[]"}, {"download", Json::number(out.download)}, {"disk", "0"}, {"room", "0"}, {"digest", Json::text(out.digest)}});
}

int run(const std::string &id, const std::string &digest, const std::string &device, const std::string &version)
{
    Report report(runtime(), id, "firmware");
    Client fwupd;
    Found found;
    Outcome out{"failed"};
    if (!find(fwupd, device, version, found))
        out.problems.push_back({fwupd.fine ? "changed" : "other", {fwupd.error ? fwupd.error->message : ""}});
    else if (planned(found).digest != digest)
        out.problems.push_back({"changed", {}});
    else {
        out.planned = 1;
        report.stage("changing", false); // a device that is being written must not be left halfway
        struct State {
            Report &report;
            FwupdClient *client;
            std::string name;
        } state{report, fwupd.client, str(fwupd_device_get_name(found.device))};
        const auto moved = +[](GObject *, GParamSpec *, gpointer data) {
            auto *now = static_cast<State *>(data);
            now->report.step(now->name, int64_t(fwupd_client_get_percentage(now->client)), 100);
        };
        g_signal_connect(fwupd.client, "notify::percentage", G_CALLBACK(moved), &state);
        g_signal_connect(fwupd.client, "device-request", G_CALLBACK(+[](FwupdClient *, FwupdRequest *request, gpointer data) { // "unplug it and plug it in again"
            auto *now = static_cast<State *>(data);
            now->report.log("the device asks: " + str(fwupd_request_get_message(request)));
            now->report.step(str(fwupd_request_get_message(request)), 0, 0);
        }), &state);
        if (!fwupd_client_set_feature_flags(fwupd.client, FwupdFeatureFlags(FWUPD_FEATURE_FLAG_REQUESTS | FWUPD_FEATURE_FLAG_ALLOW_AUTHENTICATION | FWUPD_FEATURE_FLAG_UPDATE_ACTION), nullptr, nullptr))
            report.log("this fwupd can't ask for anything during the update");
        GError *error = nullptr;
        if (fwupd_client_install_release(fwupd.client, found.device, found.release, FWUPD_INSTALL_FLAG_NONE, FWUPD_CLIENT_DOWNLOAD_FLAG_NONE, nullptr, &error)) {
            out.result = "done";
            out.changed = 1;
            out.restart = fwupd_device_has_flag(found.device, FWUPD_DEVICE_FLAG_NEEDS_REBOOT) || fwupd_device_has_flag(found.device, FWUPD_DEVICE_FLAG_NEEDS_SHUTDOWN);
        } else
            out.problems.push_back({g_error_matches(error, FWUPD_ERROR, FWUPD_ERROR_AUTH_FAILED) || g_error_matches(error, FWUPD_ERROR, FWUPD_ERROR_PERMISSION_DENIED) || (error && strstr(error->message, "obtain auth")) ? "denied" : g_error_matches(error, FWUPD_ERROR, FWUPD_ERROR_AC_POWER_REQUIRED) || g_error_matches(error, FWUPD_ERROR, FWUPD_ERROR_BATTERY_LEVEL_TOO_LOW) ? "power" : "other", {error ? error->message : ""}});
        g_clear_error(&error);
    }
    report.end(out.result, out.json());
    return 0;
}
}
