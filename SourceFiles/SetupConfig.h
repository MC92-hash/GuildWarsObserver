#pragma once
#include <string>
#include <filesystem>

class SetupConfig
{
public:
    inline static bool   first_launch_complete = false;
    inline static bool   accepted_eula = false;
    inline static std::string accepted_eula_date;
    inline static std::string dat_file_path;
    inline static std::string match_data_folder;
    inline static std::string storage_mode;     // "local", "full_cache", "online_only"
    // The discovery tour (ui/DiscoveryTour.h): "" never offered, "later:N", "done", "declined".
    inline static std::string tour_library;
    inline static std::string tour_replay;

    static void Load();
    static void Save();
    static bool IsFirstLaunch() { return !first_launch_complete; }
    static std::filesystem::path GetConfigDir();
    static std::filesystem::path GetConfigPath();
};
