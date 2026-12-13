#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

struct DeezerTrack {
    std::string id;
    std::string title;
    std::string artist;
    std::string album;
    std::string preview_url;
    std::string cover_url;
};

class DeezerClient {
public:
    bool search(const std::string& query, std::vector<DeezerTrack>& tracks,
                std::string& error) const;
    bool download_preview(const std::string& track_id, const std::string& url,
                          std::vector<uint8_t>& bytes,
                          std::string& error, const std::atomic<bool>& cancel) const;
};
