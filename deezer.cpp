#include "deezer.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <limits>
#include <memory>
#include <algorithm>

namespace {
using CurlHandle = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;

struct Response {
    std::vector<uint8_t> bytes;
    size_t limit;
    bool too_large = false;
};

size_t write_response(char* data, size_t size, size_t count, void* opaque) {
    auto& response = *static_cast<Response*>(opaque);
    if (size != 0 && count > std::numeric_limits<size_t>::max() / size) return 0;
    size_t length = size * count;
    if (length > response.limit - response.bytes.size()) {
        response.too_large = true;
        return 0;
    }
    response.bytes.insert(response.bytes.end(), data, data + length);
    return length;
}

int check_cancel(void* opaque, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<const std::atomic<bool>*>(opaque)->load() ? 1 : 0;
}

bool get(const std::string& url, Response& response, std::string& error,
         const std::atomic<bool>* cancel = nullptr, long* http_status = nullptr) {
    if (cancel && cancel->load()) {
        error = "Deezer preview cancelled.";
        return false;
    }
    CurlHandle curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) {
        error = "Could not initialize the network connection.";
        return false;
    }
    curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl.get(), CURLOPT_USERAGENT, "MelRomsPlayer/1.0");
#ifdef _WIN32
    curl_easy_setopt(curl.get(), CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif
    curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl.get(), CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, write_response);
    curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &response);
    if (cancel) {
        curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, check_cancel);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, cancel);
    }
    CURLcode result = curl_easy_perform(curl.get());
    long status = 0;
    curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status);
    if (http_status) *http_status = status;
    if (result != CURLE_OK) {
        error = response.too_large ? "Deezer response was too large."
                                  : curl_easy_strerror(result);
        return false;
    }
    if (status < 200 || status >= 300) {
        error = "Deezer returned HTTP " + std::to_string(status) + ".";
        return false;
    }
    return true;
}
}

bool DeezerClient::search(const std::string& query, std::vector<DeezerTrack>& tracks,
                          std::string& error) const {
    tracks.clear();
    error.clear();
    CurlHandle curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) {
        error = "Could not initialize the network connection.";
        return false;
    }
    char* escaped = curl_easy_escape(curl.get(), query.c_str(), static_cast<int>(query.size()));
    if (!escaped) {
        error = "Could not encode the Deezer search.";
        return false;
    }
    std::string url = "https://api.deezer.com/search?limit=25&q=" + std::string(escaped);
    curl_free(escaped);
    Response response{{}, 2 * 1024 * 1024};
    if (!get(url, response, error)) return false;
    try {
        auto json = nlohmann::json::parse(response.bytes);
        if (!json.contains("data") || !json["data"].is_array()) {
            error = "Deezer returned an invalid search response.";
            return false;
        }
        for (const auto& item : json["data"]) {
            if (!item.is_object() || !item.contains("id") || !item["id"].is_number_integer() ||
                !item.contains("preview") || !item["preview"].is_string()) continue;
            DeezerTrack track;
            track.id = std::to_string(item["id"].get<int64_t>());
            track.title = item.value("title", "");
            track.preview_url = item["preview"].get<std::string>();
            if (item.contains("artist") && item["artist"].is_object())
                track.artist = item["artist"].value("name", "");
            if (item.contains("album") && item["album"].is_object()) {
                track.album = item["album"].value("title", "");
                track.cover_url = item["album"].value("cover_medium", "");
            }
            if (!track.title.empty() && track.preview_url.rfind("https://", 0) == 0)
                tracks.push_back(std::move(track));
        }
    } catch (const nlohmann::json::exception& e) {
        error = std::string("Invalid Deezer search response: ") + e.what();
        return false;
    }
    return true;
}

bool DeezerClient::download_preview(const std::string& track_id, const std::string& url,
                                    std::vector<uint8_t>& bytes, std::string& error,
                                    const std::atomic<bool>& cancel) const {
    bytes.clear();
    error.clear();
    if (url.rfind("https://", 0) != 0) {
        error = "Deezer preview URL is invalid.";
        return false;
    }
    Response response{{}, 8 * 1024 * 1024};
    long status = 0;
    if (!get(url, response, error, &cancel, &status)) {
        if (cancel.load() || (status != 403 && status != 404)) return false;
        if (track_id.empty() || !std::all_of(track_id.begin(), track_id.end(),
                                             [](char c) { return c >= '0' && c <= '9'; })) {
            error = "Deezer track ID is invalid.";
            return false;
        }
        Response details{{}, 2 * 1024 * 1024};
        if (!get("https://api.deezer.com/track/" + track_id, details, error, &cancel)) return false;
        std::string refreshed;
        try {
            auto json = nlohmann::json::parse(details.bytes);
            refreshed = json.value("preview", "");
        } catch (const nlohmann::json::exception& e) {
            error = std::string("Invalid Deezer track response: ") + e.what();
            return false;
        }
        if (refreshed.rfind("https://", 0) != 0) {
            error = "Deezer no longer provides a preview for this track.";
            return false;
        }
        response.bytes.clear();
        if (!get(refreshed, response, error, &cancel)) return false;
    }
    if (response.bytes.empty()) {
        error = "Deezer returned an empty preview.";
        return false;
    }
    error.clear();
    bytes = std::move(response.bytes);
    return true;
}
