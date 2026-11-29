#include "pch.h"
#include "draw_ui.h"
#include "RunLog.h"
#include "draw_gui_for_open_dat_file.h"
#include "draw_first_launch.h"
#include "Net/UpdateChecker.h"
#include "draw_update_panel.h"
#include "build_config.h"
#include "draw_setup_wizard.h"
#include "SetupConfig.h"
#include "draw_dat_load_progress_bar.h"
#include "draw_debug_match_metadata.h"
#include "draw_picking_info.h"
#include "draw_replay_browser.h"
// The Wardrobe is a private sub-application: the public tree carries its declaration and the
// switch that reaches it, and nothing else about it.
#include "WardrobeApp.h"
#include "Meta/MetaModule.h"
#include "Trials/TrialsModule.h"
#include "GuiGlobalConstants.h"
#include "GraphicsSettingsUI.h"
#include "ui/ui_kit.h"
#include "ui/app_navigation.h"
#include "TextureCache.h"
#include "CursorSystem.h"
#include "ReplayLibrary.h"
#include "FolderWatcher.h"
#include "FontConfig.h"
#include "ReplayHotkeys.h"
#include "CustomFileBrowser.h"
#include "Net/SyncEngine.h"
#include <windows.h>
#include <filesystem>

extern FileType selected_file_type;
extern HSTREAM selected_audio_stream_handle;
extern std::string selected_text_file_str;
extern std::vector<uint8_t> selected_raw_data;
bool dat_manager_to_show_changed = false;
bool dat_compare_filter_result_changed = false;
bool custom_file_info_changed = false;
std::unordered_set<uint32_t> dat_compare_filter_result;

static bool s_settingsOpen = false;
// Opened by the discovery tour (its "Your files" step): shown from the top, closed by the tour.
static bool s_settingsByTour = false;
static bool s_settingsScrollTop = false;

void draw_ui_show_settings_for_tour(bool show)
{
	if (show && !s_settingsOpen)
	{
		s_settingsOpen = true;
		s_settingsByTour = true;
		s_settingsScrollTop = true;
	}
	else if (!show && s_settingsByTour)
	{
		s_settingsOpen = false;
		s_settingsByTour = false;
	}
}
static bool s_licenceModalOpen = false;

static void SettingsReplaySensitivityRow(const char* sliderId, const char* label, float* pStored)
{
	float v = *pStored;
	ImGui::TextUnformatted(label);
	float rowW = ImGui::GetContentRegionAvail().x;
	ImGui::SetNextItemWidth(std::max(180.f, rowW - 64.f));
	std::string sid = "##settings";
	sid += sliderId;
	if (ImGui::SliderFloat(sid.c_str(), &v,
			GuiGlobalConstants::kMinReplayCameraSensitivityMultiplier,
			GuiGlobalConstants::kMaxReplayCameraSensitivityMultiplier, ""))
	{
		*pStored = GuiGlobalConstants::ClampReplayCameraSensitivityMultiplier(v);
		GuiGlobalConstants::SaveSettings();
	}
	ImGui::SameLine(0.f, 8.f);
	ImGui::Text("%.2fx", *pStored);
}

// Cloud storage settings state
static SyncEngine* s_syncEnginePtr = nullptr;
static FolderWatcher* s_folderWatcherPtr = nullptr;
static bool s_storageNeedsRestart = false;

static void draw_settings_window()
{
	if (!s_settingsOpen) return;

	using Clock = std::chrono::steady_clock;

	// File Paths state (persistent across frames while window is open)
	static char datBuf[512] = "";
	static DatValidation datVal = DatValidation::None;
	static std::string autoDetectMsg;
	static bool datDialogOpen = false;

	static char folderBuf[512] = "";
	static FolderValidation folderVal = FolderValidation::None;
	static bool folderDialogOpen = false;
	static char looksBuf[4096] = "";
	static bool looksDialogOpen = false;
	static std::string looksMessage;

	static bool initialized = false;
	static Clock::time_point datSaveTime;
	static bool datSaved = false;
	static Clock::time_point folderSaveTime;
	static bool folderSaved = false;

	if (!initialized)
	{
		initialized = true;
		const auto activeLooks = GuiGlobalConstants::GetLooksFolder().u8string();
		const std::string looksCurrent = GuiGlobalConstants::saved_looks_folder_path.empty()
			? std::string(reinterpret_cast<const char*>(activeLooks.data()), activeLooks.size())
			: GuiGlobalConstants::saved_looks_folder_path;
		strncpy_s(looksBuf, looksCurrent.c_str(), _TRUNCATE);

		std::string datCur = SetupConfig::dat_file_path;
		if (datCur.empty()) datCur = GuiGlobalConstants::saved_gw_dat_path;
		size_t dlen = std::min(datCur.size(), sizeof(datBuf) - 1);
		if (dlen > 0) memcpy(datBuf, datCur.c_str(), dlen);
		datBuf[dlen] = '\0';
		if (datBuf[0] != '\0') datVal = ValidateDatPath(datBuf);

		std::string folCur;
		// For cloud modes, prefer the actual cache dir next to the executable
		if (GuiGlobalConstants::storage_mode != "local")
			folCur = GuiGlobalConstants::GetMatchCacheDir();
		if (folCur.empty()) folCur = GuiGlobalConstants::saved_match_data_folder_path;
		if (folCur.empty()) folCur = SetupConfig::match_data_folder;
		size_t flen = std::min(folCur.size(), sizeof(folderBuf) - 1);
		if (flen > 0) memcpy(folderBuf, folCur.c_str(), flen);
		folderBuf[flen] = '\0';
		if (folderBuf[0] != '\0') folderVal = ValidateMatchFolder(folderBuf);

		datSaved = false;
		folderSaved = false;
	}

	ImGui::SetNextWindowSize(ImVec2(580, 860), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Settings", &s_settingsOpen, ImGuiWindowFlags_NoCollapse))
	{
		ImGui::End();
		return;
	}

	if (s_settingsScrollTop)
	{
		ImGui::SetScrollY(0.0f);
		s_settingsScrollTop = false;
	}
	if (!s_settingsOpen) s_settingsByTour = false;   // closed by its own button

	// ──── Data Source Section ────────────────────────────────────
	// The discovery tour's "Your files": from here to the end of File Paths.
	const float tourFilesTop = ImGui::GetCursorScreenPos().y;
	ImGui::SeparatorText("Data Source");

	const std::string& mode = GuiGlobalConstants::storage_mode;

	// Mode selection
	int modeChoice = (mode == "full_cache") ? 1 : (mode == "online_only") ? 2 : 0;
	int prevChoice = modeChoice;

	if (ImGui::RadioButton("Local", &modeChoice, 0)){}
#if GWO_CLOUD_ENABLED
	ImGui::SameLine(0, 16);
	if (ImGui::RadioButton("Cloud + Local Cache", &modeChoice, 1)){}
	ImGui::SameLine(0, 16);
	if (ImGui::RadioButton("Cloud Only", &modeChoice, 2)){}
#endif

	// Description text for each mode
	switch (modeChoice)
	{
	case 0:
		ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.f),
			"Load matches from a local folder only.");
		break;
	case 1:
		ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.f),
			"Download all matches from cloud storage and keep a local copy.");
		break;
	case 2:
		ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.f),
			"Stream matches on demand from cloud storage. No permanent local copy.");
		break;
	}

	if (modeChoice != prevChoice)
	{
		switch (modeChoice)
		{
		case 0: GuiGlobalConstants::storage_mode = "local";       break;
		case 1: GuiGlobalConstants::storage_mode = "full_cache";  break;
		case 2: GuiGlobalConstants::storage_mode = "online_only"; break;
		}

		// Auto-set cache dir for cloud modes
		if (modeChoice > 0)
		{
			std::string cacheDir = GuiGlobalConstants::GetMatchCacheDir();
			SetupConfig::match_data_folder = cacheDir;
			GuiGlobalConstants::saved_match_data_folder_path = cacheDir;
		}

		SetupConfig::storage_mode = GuiGlobalConstants::storage_mode;
		SetupConfig::Save();
		GuiGlobalConstants::SaveSettings();
		s_storageNeedsRestart = true;
	}

	// Sync status (shown for cloud modes)
	if (s_syncEnginePtr && modeChoice > 0)
	{
		ImGui::Spacing();
		auto syncState = s_syncEnginePtr->GetState();
		ImGui::Text("Sync:");
		ImGui::SameLine();
		switch (syncState)
		{
		case SyncEngine::State::Idle:
			ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.f), "Idle");
			break;
		case SyncEngine::State::FetchingIndex:
			ImGui::TextColored(ImVec4(0.9f, 0.9f, 0.3f, 1.f), "Fetching index...");
			break;
		case SyncEngine::State::Downloading:
		{
			int dl = s_syncEnginePtr->GetDownloadedCount();
			int total = s_syncEnginePtr->GetTotalToDownload();
			float progress = s_syncEnginePtr->GetProgress();
			ImGui::TextColored(ImVec4(0.9f, 0.9f, 0.3f, 1.f), "Downloading %d / %d", dl, total);
			ImGui::ProgressBar(progress, ImVec2(-1.f, 14.f));
			break;
		}
		case SyncEngine::State::Complete:
		{
			int newCount = s_syncEnginePtr->GetNewMatchCount();
			if (newCount > 0)
				ImGui::TextColored(ImVec4(0.25f, 0.75f, 0.37f, 1.f), "Synced (%d new)", newCount);
			else
				ImGui::TextColored(ImVec4(0.25f, 0.75f, 0.37f, 1.f), "Up to date");
			break;
		}
		case SyncEngine::State::Error:
		{
			ImGui::TextColored(ImVec4(0.88f, 0.47f, 0.19f, 1.f), "Error");
			std::string err = s_syncEnginePtr->GetLastError();
			if (!err.empty())
			{
				ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
				ImGui::TextColored(ImVec4(0.7f, 0.4f, 0.4f, 1.f), "%s", err.c_str());
				ImGui::PopTextWrapPos();
			}
			break;
		}
		}
	}

	// Restart notice
	if (s_storageNeedsRestart)
	{
		ImGui::Spacing();
		ImGui::TextColored(ImVec4(0.9f, 0.9f, 0.3f, 1.f),
		                   "Restart the application to apply changes.");
	}

	// ──── Performance Section ───────────────────────────────────
	ImGui::Spacing();
	ImGui::SeparatorText("Performance");
	DrawGraphicsSettingsControls();

	// ──── File Paths Section ────────────────────────────────────
	ImGui::Spacing();
	ImGui::SeparatorText("File Paths");

	float contentW = ImGui::GetContentRegionAvail().x;
	float browseW = 80.f;
	float saveW = 70.f;
	float inputW = contentW - browseW - saveW - 20.f;

	// -- Guild Wars DAT File --
	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Guild Wars DAT File");
	ImGui::Dummy(ImVec2(0, 4.f));

	{
		ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.f, 0.f, 0.f, 0.4f));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
		ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.f, 1.f, 1.f, 0.15f));

		ImGui::SetNextItemWidth(inputW);
		if (ImGui::InputText("##settingsdatpath", datBuf, sizeof(datBuf)))
		{
			datVal = ValidateDatPath(datBuf);
			autoDetectMsg.clear();
		}

		ImGui::PopStyleColor(2);
		ImGui::PopStyleVar(2);

		ImGui::SameLine(0.f, 4.f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
		if (ImGui::Button("Browse##dat", ImVec2(browseW, 0)))
		{
			std::string initial = "C:\\";
			if (datBuf[0] != '\0')
			{
				auto parent = std::filesystem::path(datBuf).parent_path();
				if (std::filesystem::exists(parent))
					initial = parent.string();
			}
			CustomFileBrowser::Instance().Open("SettingsChooseGwDat", "Select Gw.dat",
				CustomFileBrowser::Mode::SelectFile, ".dat", initial);
			datDialogOpen = true;
		}
		ImGui::PopStyleVar();

		ImGui::SameLine(0.f, 4.f);
		{
			bool canSave = (datVal == DatValidation::Valid);
			if (!canSave) ImGui::BeginDisabled();
			ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
			if (ImGui::Button("Save##dat", ImVec2(saveW, 0)) && canSave)
			{
				std::string p(datBuf);
				SetupConfig::dat_file_path = p;
				SetupConfig::Save();
				GuiGlobalConstants::saved_gw_dat_path = p;
				GuiGlobalConstants::SaveSettings();
				std::wstring wp(p.begin(), p.end());
				gw_dat_path = wp;
				gw_dat_path_set = true;
				datSaved = true;
				datSaveTime = Clock::now();
			}
			ImGui::PopStyleVar();
			if (!canSave) ImGui::EndDisabled();
		}
	}

	// DAT validation feedback
	{
		switch (datVal)
		{
		case DatValidation::Valid:
			ImGui::TextColored(ImVec4(0.25f, 0.75f, 0.37f, 1.f), "OK - DAT file found");
			break;
		case DatValidation::NotFound:
			ImGui::TextColored(ImVec4(0.8f, 0.19f, 0.19f, 1.f), "X  File not found at this path");
			break;
		case DatValidation::WrongType:
			ImGui::TextColored(ImVec4(0.8f, 0.19f, 0.19f, 1.f),
				"X  This does not appear to be a Guild Wars DAT file");
			break;
		case DatValidation::TooSmall:
			ImGui::TextColored(ImVec4(0.8f, 0.19f, 0.19f, 1.f),
				"X  File too small -- is this the correct file?");
			break;
		default:
			ImGui::Dummy(ImVec2(0, ImGui::GetFontSize()));
			break;
		}

		if (datSaved)
		{
			float elapsed = std::chrono::duration<float>(Clock::now() - datSaveTime).count();
			if (elapsed < 2.f)
			{
				float alpha = std::max(0.f, 1.f - (elapsed - 1.5f) / 0.5f);
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(0.25f, 0.75f, 0.37f, alpha), "Saved");
			}
			else
				datSaved = false;
		}

		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.06f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.10f));
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.83f, 0.63f, 0.13f, 1.f));
		if (ImGui::SmallButton("[ Auto-detect ]##settings"))
		{
			std::string found = TryAutoDetectDat();
			if (!found.empty())
			{
				size_t len = std::min(found.size(), sizeof(datBuf) - 1);
				memcpy(datBuf, found.c_str(), len);
				datBuf[len] = '\0';
				datVal = ValidateDatPath(datBuf);
				autoDetectMsg.clear();
			}
			else
				autoDetectMsg = "Could not auto-detect. Please browse manually.";
		}
		ImGui::PopStyleColor(4);
		if (!autoDetectMsg.empty())
			ImGui::TextColored(ImVec4(0.88f, 0.65f, 0.20f, 1.f), "%s", autoDetectMsg.c_str());
	}

	ImGui::Dummy(ImVec2(0, 12.f));

	// -- Match Data Folder --
	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Match Data Folder (Library)");
	ImGui::Dummy(ImVec2(0, 4.f));

	{
		ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.f, 0.f, 0.f, 0.4f));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
		ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.f, 1.f, 1.f, 0.15f));

		ImGui::SetNextItemWidth(inputW);
		if (ImGui::InputText("##settingsfolderpath", folderBuf, sizeof(folderBuf)))
			folderVal = ValidateMatchFolder(folderBuf);

		ImGui::PopStyleColor(2);
		ImGui::PopStyleVar(2);

		ImGui::SameLine(0.f, 4.f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
		if (ImGui::Button("Browse##folder", ImVec2(browseW, 0)))
		{
			std::string initial = "C:\\";
			if (folderBuf[0] != '\0')
			{
				std::filesystem::path p(folderBuf);
				if (std::filesystem::exists(p) && std::filesystem::is_directory(p))
					initial = p.string();
			}
			CustomFileBrowser::Instance().Open("SettingsChooseMatchFolder",
				"Select Match Data Folder", CustomFileBrowser::Mode::SelectFolder, nullptr, initial);
			folderDialogOpen = true;
		}
		ImGui::PopStyleVar();

		ImGui::SameLine(0.f, 4.f);
		{
			bool canSave = (folderVal == FolderValidation::Valid ||
			                folderVal == FolderValidation::ValidEmpty);
			if (!canSave) ImGui::BeginDisabled();
			ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
			if (ImGui::Button("Save##folder", ImVec2(saveW, 0)) && canSave)
			{
				std::string p(folderBuf);
				SetupConfig::match_data_folder = p;
				SetupConfig::Save();
				GuiGlobalConstants::saved_match_data_folder_path = p;
				GuiGlobalConstants::SaveSettings();
				if (s_folderWatcherPtr)
					s_folderWatcherPtr->Restart(p);
				folderSaved = true;
				folderSaveTime = Clock::now();
			}
			ImGui::PopStyleVar();
			if (!canSave) ImGui::EndDisabled();
		}
	}

	// Folder validation feedback
	{
		switch (folderVal)
		{
		case FolderValidation::Valid:
			ImGui::TextColored(ImVec4(0.25f, 0.75f, 0.37f, 1.f), "OK - Folder found");
			break;
		case FolderValidation::ValidEmpty:
			ImGui::TextColored(ImVec4(0.88f, 0.47f, 0.19f, 1.f),
				"No match files found. You can still save -- files can be added later.");
			break;
		case FolderValidation::NotFound:
			ImGui::TextColored(ImVec4(0.8f, 0.19f, 0.19f, 1.f), "X  Folder not found at this path");
			break;
		case FolderValidation::NotFolder:
			ImGui::TextColored(ImVec4(0.8f, 0.19f, 0.19f, 1.f), "X  This path is not a folder");
			break;
		case FolderValidation::NotReadable:
			ImGui::TextColored(ImVec4(0.8f, 0.19f, 0.19f, 1.f),
				"X  Cannot read this folder -- check permissions");
			break;
		default:
			ImGui::Dummy(ImVec2(0, ImGui::GetFontSize()));
			break;
		}

		if (folderSaved)
		{
			float elapsed = std::chrono::duration<float>(Clock::now() - folderSaveTime).count();
			if (elapsed < 2.f)
			{
				float alpha = std::max(0.f, 1.f - (elapsed - 1.5f) / 0.5f);
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(0.25f, 0.75f, 0.37f, alpha), "Saved");
			}
			else
				folderSaved = false;
		}
	}

	// ──── Replay Camera ─────────────────────────────────────────
	ImGui::Spacing();
	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Saved Looks Folder (Wardrobe)");
	ImGui::Dummy(ImVec2(0, 4.f));
	// the same field as the match data folder's: dark ground, a faint border
	ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.f, 0.f, 0.f, 0.4f));
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.f);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
	ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.f, 1.f, 1.f, 0.15f));
	ImGui::SetNextItemWidth(inputW);
	if (ImGui::InputText("##settingslookspath", looksBuf, sizeof(looksBuf)))
		looksMessage.clear();
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar();
	ImGui::SameLine(0.f, 4.f);
	if (ImGui::Button("Browse##looks", ImVec2(browseW, 0)))
	{
		CustomFileBrowser::Instance().Open("SettingsChooseLooksFolder", "Select Saved Looks Folder",
			CustomFileBrowser::Mode::SelectFolder, nullptr, looksBuf);
		looksDialogOpen = true;
	}
	ImGui::SameLine(0.f, 4.f);
	ImGui::BeginDisabled(looksBuf[0] == '\0');
	if (ImGui::Button("Save##looks", ImVec2(saveW, 0)))
	{
		std::error_code ec;
		const auto folder = std::filesystem::u8path(looksBuf);
		if (!folder.is_absolute())
			looksMessage = "Please choose an absolute folder path.";
		else
		{
			std::filesystem::create_directories(folder, ec);
			if (ec)
				looksMessage = "Could not use this folder: " + ec.message();
			else
			{
				const auto probe = folder / (L".gwo-write-check-" + std::to_wstring(GetCurrentProcessId()) +
					L"-" + std::to_wstring(GetTickCount64()));
				HANDLE file = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
					FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
				if (file == INVALID_HANDLE_VALUE)
					looksMessage = "Cannot write to this folder. Please choose a writable folder.";
				else
				{
					CloseHandle(file);
					GuiGlobalConstants::saved_looks_folder_path = looksBuf;
					GuiGlobalConstants::SaveSettings();
					looksMessage = "Saved. Restart GW Observer to use this folder.";
				}
			}
		}
	}
	ImGui::EndDisabled();
	ImGui::PopStyleVar();
	ImGui::TextWrapped("Changes apply after restarting. Existing looks stay in their current folder; copy them to the new folder to keep using them.");
	if (!looksMessage.empty())
		ImGui::TextWrapped("%s", looksMessage.c_str());
	ImGui::Spacing();
	{
		const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
		const float top = std::max(tourFilesTop - 4.f, wp.y + ImGui::GetFrameHeight());
		const float bottom = std::min(ImGui::GetCursorScreenPos().y, wp.y + ws.y - 2.f);
		if (bottom > top)
			tour::AnchorRect("settings.files", ImVec2(wp.x + 4.f, top), ImVec2(wp.x + ws.x - 4.f, bottom));
	}
	ImGui::SeparatorText("Replay Camera");
	ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.f),
		"Vertical field of view for match replay windows (applies immediately).");
	ImGui::Dummy(ImVec2(0, 4.f));
	{
		float fovDeg = GuiGlobalConstants::replay_camera_fov_degrees;
		ImGui::TextUnformatted("Camera Field of View");
		float rowW = ImGui::GetContentRegionAvail().x;
		ImGui::SetNextItemWidth(std::max(180.f, rowW - 52.f));
		if (ImGui::SliderFloat("##settingsReplayFov", &fovDeg,
				GuiGlobalConstants::kMinReplayCameraFovDegrees,
				GuiGlobalConstants::kMaxReplayCameraFovDegrees, ""))
		{
			GuiGlobalConstants::replay_camera_fov_degrees =
				GuiGlobalConstants::ClampReplayCameraFovDegrees(fovDeg);
			GuiGlobalConstants::SaveSettings();
			MapBrowser::NotifyReplayWindowsReplayCameraFovChanged();
		}
		ImGui::SameLine(0.f, 8.f);
		ImGui::Text("%.0f°", GuiGlobalConstants::replay_camera_fov_degrees);
	}

	ImGui::Dummy(ImVec2(0, 8.f));
	ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.f),
		"Mouse and keyboard camera speeds (applies immediately). Keyboard bindings are under Keybindings.");
	ImGui::Dummy(ImVec2(0, 4.f));
	SettingsReplaySensitivityRow("ReplayPan", "Pan Speed (left drag)",
		&GuiGlobalConstants::replay_camera_pan_speed_multiplier);
	ImGui::Dummy(ImVec2(0, 6.f));
	SettingsReplaySensitivityRow("ReplayRot", "Rotation Speed (right drag)",
		&GuiGlobalConstants::replay_camera_rotation_speed_multiplier);
	ImGui::Dummy(ImVec2(0, 6.f));
	SettingsReplaySensitivityRow("ReplayZoom", "Zoom Speed (mouse wheel)",
		&GuiGlobalConstants::replay_camera_zoom_speed_multiplier);
	ImGui::Dummy(ImVec2(0, 6.f));
	SettingsReplaySensitivityRow("ReplayKbd", "Keyboard Move Speed (W/Q/S/D default)",
		&GuiGlobalConstants::replay_camera_keyboard_speed_multiplier);

	// ──── Font Section ──────────────────────────────────────────
	ImGui::Spacing();
	ImGui::SeparatorText("Font");

	int currentFont = GuiGlobalConstants::saved_font_index;
	if (currentFont < 0 || currentFont >= g_fontTableCount)
		currentFont = 0;

	if (ImGui::BeginCombo("Font Family", g_fontTable[currentFont].displayName))
	{
		for (int i = 0; i < g_fontTableCount; i++)
		{
			bool selected = (i == currentFont);
			if (ImGui::Selectable(g_fontTable[i].displayName, selected))
			{
				GuiGlobalConstants::saved_font_index = i;
				GuiGlobalConstants::font_needs_rebuild = true;
				GuiGlobalConstants::SaveSettings();
			}
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}

	float fontSize = GuiGlobalConstants::saved_font_size;
	if (ImGui::SliderFloat("Font Size", &fontSize, 10.0f, 28.0f, "%.0f px"))
	{
		GuiGlobalConstants::saved_font_size = fontSize;
		GuiGlobalConstants::font_needs_rebuild = true;
		GuiGlobalConstants::SaveSettings();
	}

	ImGui::Spacing();
	ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "Font changes apply immediately.");

	// ──── Browser Section ──────────────────────────────────────────
	ImGui::Spacing();
	ImGui::SeparatorText("Browser");

	ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
		"Choose how the match list is displayed in the replay browser.");
	ImGui::Dummy(ImVec2(0, 4.f));

	{
		// [2026-11-22] The Library page, or the legacy layout (whose view is chosen below).
		int layout = GuiGlobalConstants::replay_library_legacy;
		if (ImGui::RadioButton("Library page", &layout, 0))
		{
			GuiGlobalConstants::replay_library_legacy = 0;
			GuiGlobalConstants::SaveSettings();
		}
		ImGui::SameLine(0, 16);
		if (ImGui::RadioButton("Legacy layout", &layout, 1))
		{
			GuiGlobalConstants::replay_library_legacy = 1;
			GuiGlobalConstants::SaveSettings();
		}
		ImGui::Dummy(ImVec2(0, 4.f));

		// The page's size: Auto is 100% from 1920 px wide, shrinking with a narrower window to 80%.
		if (layout == 0)
		{
			static const int kSizes[] = { 0, 80, 90, 100, 110, 125, 150, 175 };
			static const char* const kLabels[] = { "Auto (100%, smaller on small windows)", "80%", "90%", "100%", "110%", "125%", "150%", "175%" };
			int current = 0;
			for (int i = 0; i < IM_ARRAYSIZE(kSizes); i++)
				if (kSizes[i] == GuiGlobalConstants::replay_library_size) current = i;
			ImGui::TextUnformatted("Library size");
			ImGui::SameLine(0, 8);
			ImGui::SetNextItemWidth(220.f);
			if (ImGui::Combo("##library_size", &current, kLabels, IM_ARRAYSIZE(kLabels)))
			{
				GuiGlobalConstants::replay_library_size = kSizes[current];
				GuiGlobalConstants::SaveSettings();
			}

			// The selected match's hall behind the page and its glass panels.
			static const char* const kBackdrops[] = { "Normal", "Subtle", "Off" };
			int backdrop = std::clamp(GuiGlobalConstants::replay_library_backdrop, 0, 2);
			ImGui::TextUnformatted("Background");
			ImGui::SameLine(0, 8);
			ImGui::SetNextItemWidth(220.f);
			if (ImGui::Combo("##library_backdrop", &backdrop, kBackdrops, IM_ARRAYSIZE(kBackdrops)))
			{
				GuiGlobalConstants::replay_library_backdrop = backdrop;
				GuiGlobalConstants::SaveSettings();
			}
			ImGui::Dummy(ImVec2(0, 4.f));
		}
	}

	if (GuiGlobalConstants::replay_library_legacy != 0)
	{
		int viewMode = GuiGlobalConstants::replay_card_gallery_mode;
		if (ImGui::RadioButton("Table View", &viewMode, 0))
		{
			GuiGlobalConstants::replay_card_gallery_mode = 0;
			GuiGlobalConstants::SaveSettings();
			g_invalidateFilters = true;
		}
		ImGui::SameLine(0, 16);
		if (ImGui::RadioButton("Card Gallery", &viewMode, 1))
		{
			GuiGlobalConstants::replay_card_gallery_mode = 1;
			GuiGlobalConstants::SaveSettings();
			g_invalidateFilters = true;
		}

		if (viewMode == 1)
		{
			ImGui::Dummy(ImVec2(0, 4.f));
			ImGui::TextUnformatted("Grid Columns");
			ImGui::SameLine(0, 8);
			int cols = GuiGlobalConstants::replay_gallery_columns;
			ImGui::SetNextItemWidth(120.f);
			if (ImGui::SliderInt("##gallery_cols", &cols, 2, 4))
			{
				GuiGlobalConstants::replay_gallery_columns = cols;
				GuiGlobalConstants::SaveSettings();
			}
		}
	}

	// ──── Keybindings Section ──────────────────────────────────────
	ImGui::Spacing();
	ImGui::SeparatorText("Keybindings");

	static ReplayHotkeys editingKeys;
	static bool keysNeedInit = true;
	if (keysNeedInit)
	{
		editingKeys = ReplayHotkeys::Get();
		keysNeedInit = false;
	}

	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Replay Transport");
	ImGui::Dummy(ImVec2(0, 2.f));
	HotkeyInput("Rewind 5 seconds",    &editingKeys.rewind5s);
	HotkeyInput("Forward 5 seconds",   &editingKeys.forward5s);
	HotkeyInput("Play / Pause",        &editingKeys.playPause);
	HotkeyInput("Speed Up",            &editingKeys.speedUp);
	HotkeyInput("Slow Down",           &editingKeys.speedDown);

	ImGui::Spacing();
	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Overlay Toggles");
	ImGui::Dummy(ImVec2(0, 2.f));
	HotkeyInput("Range Rings",         &editingKeys.toggleRangeRings);
	HotkeyInput("Skill Lasers",        &editingKeys.toggleSkillLasers);
	HotkeyInput("Drawing Toolbar",     &editingKeys.toggleDrawingBar);
	HotkeyInput("Morale Panel",        &editingKeys.toggleMoralePanel);
	HotkeyInput("Event Timeline",      &editingKeys.toggleEventTimeline);
	HotkeyInput("Lord Damage Panel", &editingKeys.toggleLordDamage);
	HotkeyInput("Heatmap",             &editingKeys.toggleHeatmap);
	HotkeyInput("Piano Roll",          &editingKeys.togglePianoRoll);
	HotkeyInput("Highlights",          &editingKeys.toggleHighlights);
	HotkeyInput("Next Highlight",      &editingKeys.nextHighlight);
	HotkeyInput("Previous Highlight",  &editingKeys.prevHighlight);
	HotkeyInput("Minimap",             &editingKeys.toggleMinimap);

	ImGui::Spacing();
	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Camera & View");
	ImGui::Dummy(ImVec2(0, 2.f));
	HotkeyInput("Auto Camera",         &editingKeys.toggleAutoCamera);
	HotkeyInput("Fog of War",          &editingKeys.toggleFogOfWar);
	HotkeyInput("Top View",            &editingKeys.toggleTopView);
	HotkeyInput("Exit Follow Mode",    &editingKeys.exitFollowMode);

	ImGui::Spacing();
	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Camera Movement");
	ImGui::Dummy(ImVec2(0, 2.f));
	HotkeyInput("Move Forward",        &editingKeys.camForward);
	HotkeyInput("Move Backward",       &editingKeys.camBackward);
	HotkeyInput("Strafe Left",         &editingKeys.camStrafeLeft);
	HotkeyInput("Strafe Right",        &editingKeys.camStrafeRight);

	ImGui::Spacing();
	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Camera Options");
	ImGui::Dummy(ImVec2(0, 2.f));
	ImGui::Checkbox("Invert Mouse X (horizontal)", &editingKeys.invertMouseX);
	ImGui::Checkbox("Invert Mouse Y (vertical)",   &editingKeys.invertMouseY);

	ImGui::Spacing();
	ImGui::TextColored(ImVec4(0.83f, 0.63f, 0.13f, 1.f), "Wardrobe");
	ImGui::Dummy(ImVec2(0, 2.f));
	// FIXED KEYS, so a read-only list and not a row of pickers - see kWardrobeShortcuts. The
	// duplicate-binding check below looks only at the rebindable keys, as it always has.
	for (const auto& shortcutRow : kWardrobeShortcuts)
	{
		ImGui::TextColored(ImVec4(0.88f, 0.88f, 0.90f, 1.f), "%s", shortcutRow.keys);
		ImGui::SameLine(190.f);
		ImGui::TextColored(ImVec4(0.63f, 0.63f, 0.67f, 1.f), "%s", shortcutRow.what);
	}


	ImGui::Spacing();
	ImGui::Separator();
	ImGui::Spacing();

	// Duplicate key warning
	{
		int allKeys[] = {
			editingKeys.rewind5s, editingKeys.forward5s, editingKeys.playPause,
			editingKeys.speedUp, editingKeys.speedDown,
			editingKeys.toggleRangeRings, editingKeys.toggleSkillLasers,
			editingKeys.toggleDrawingBar, editingKeys.toggleMoralePanel,
			editingKeys.toggleEventTimeline, editingKeys.toggleLordDamage,
			editingKeys.toggleAutoCamera, editingKeys.toggleFogOfWar,
			editingKeys.toggleTopView, editingKeys.togglePianoRoll,
			editingKeys.toggleHighlights, editingKeys.nextHighlight, editingKeys.prevHighlight,
			editingKeys.toggleHeatmap, editingKeys.toggleMinimap,
			editingKeys.exitFollowMode,
			editingKeys.camForward, editingKeys.camBackward,
			editingKeys.camStrafeLeft, editingKeys.camStrafeRight
		};
		constexpr int count = sizeof(allKeys) / sizeof(allKeys[0]);
		bool hasDupe = false;
		for (int i = 0; i < count && !hasDupe; i++)
			for (int j = i + 1; j < count && !hasDupe; j++)
				if (allKeys[i] == allKeys[j]) hasDupe = true;
		if (hasDupe)
			ImGui::TextColored(ImVec4(0.88f, 0.47f, 0.19f, 1.f),
				"Warning: Duplicate key bindings detected.");
	}

	static bool keySaved = false;
	static std::chrono::steady_clock::time_point keySaveTime;

	if (ImGui::Button("Save Keybindings", ImVec2(150, 0)))
	{
		ReplayHotkeys::Get() = editingKeys;
		ReplayHotkeys::Get().Save();
		keySaved = true;
		keySaveTime = std::chrono::steady_clock::now();
	}
	ImGui::SameLine();
	if (ImGui::Button("Reset to Defaults", ImVec2(150, 0)))
	{
		editingKeys.ResetToDefaults();
		ReplayHotkeys::Get() = editingKeys;
		ReplayHotkeys::Get().Save();
		keySaved = true;
		keySaveTime = std::chrono::steady_clock::now();
	}

	if (keySaved)
	{
		float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - keySaveTime).count();
		if (elapsed < 2.f)
		{
			float alpha = std::max(0.f, 1.f - (elapsed - 1.5f) / 0.5f);
			ImGui::SameLine();
			ImGui::TextColored(ImVec4(0.25f, 0.75f, 0.37f, alpha), "Saved");
		}
		else
			keySaved = false;
	}

	if (GuiGlobalConstants::IsDeveloperMode())
	{
		ImGui::SeparatorText("Contributor");
		ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.f),
			"Enter a contributor key to enable build naming.");

		static char contribBuf[256] = "";
		static bool contribInit = false;
		static bool contribValid = false;
		if (!contribInit)
		{
			contribInit = true;
			size_t len = std::min(GuiGlobalConstants::contributor_key.size(), sizeof(contribBuf) - 1);
			if (len > 0) memcpy(contribBuf, GuiGlobalConstants::contributor_key.c_str(), len);
			contribBuf[len] = '\0';
			if (contribBuf[0] != '\0')
				contribValid = GuiGlobalConstants::ValidateContributorKey(contribBuf);
		}

		ImGui::SetNextItemWidth(-1);
		if (ImGui::InputTextWithHint("##contributor_key", "Contributor Key", contribBuf, sizeof(contribBuf),
			ImGuiInputTextFlags_Password))
		{
			GuiGlobalConstants::contributor_key = contribBuf;
			contribValid = (contribBuf[0] != '\0') && GuiGlobalConstants::ValidateContributorKey(contribBuf);
			GuiGlobalConstants::SaveSettings();
		}

		if (contribBuf[0] == '\0')
			ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.f), "No key set. Builds are read-only.");
		else if (contribValid)
			ImGui::TextColored(ImVec4(0.25f, 0.75f, 0.37f, 1.f), "Valid key. Build naming enabled.");
		else
			ImGui::TextColored(ImVec4(0.9f, 0.3f, 0.3f, 1.f), "Invalid key.");
	}

	ImGui::End();

	// ──── File dialogs (must be drawn outside the Settings window) ──
	if (datDialogOpen && CustomFileBrowser::Instance().Display("SettingsChooseGwDat"))
	{
		if (CustomFileBrowser::Instance().IsOk())
		{
			std::string fp = CustomFileBrowser::Instance().GetSelectedPath();
			size_t len = std::min(fp.size(), sizeof(datBuf) - 1);
			memcpy(datBuf, fp.c_str(), len);
			datBuf[len] = '\0';
			datVal = ValidateDatPath(datBuf);
			autoDetectMsg.clear();
		}
		CustomFileBrowser::Instance().Close();
		datDialogOpen = false;
	}

	if (folderDialogOpen && CustomFileBrowser::Instance().Display("SettingsChooseMatchFolder"))
	{
		if (CustomFileBrowser::Instance().IsOk())
		{
			std::string fp = CustomFileBrowser::Instance().GetSelectedPath();
			size_t len = std::min(fp.size(), sizeof(folderBuf) - 1);
			memcpy(folderBuf, fp.c_str(), len);
			folderBuf[len] = '\0';
			folderVal = ValidateMatchFolder(folderBuf);
		}
		CustomFileBrowser::Instance().Close();
		folderDialogOpen = false;
	}
	if (looksDialogOpen && CustomFileBrowser::Instance().Display("SettingsChooseLooksFolder"))
	{
		if (CustomFileBrowser::Instance().IsOk())
		{
			strncpy_s(looksBuf, CustomFileBrowser::Instance().GetSelectedPath().c_str(), _TRUNCATE);
			looksMessage.clear();
		}
		CustomFileBrowser::Instance().Close();
		looksDialogOpen = false;
	}

	if (!s_settingsOpen)
	{
		initialized = false;
		keysNeedInit = true;
	}
}

void draw_ui(std::map<int, std::unique_ptr<DATManager>>& dat_managers, int& dat_manager_to_show, MapRenderer* map_renderer, PickingInfo picking_info,
	std::vector<std::vector<std::string>>& csv_data, int& FPS_target, DX::StepTimer& timer, ExtractPanelInfo& extract_panel_info, bool& msaa_changed,
	int& msaa_level_index, const std::vector<std::pair<int, int>>& msaa_levels, std::unordered_map<int, std::vector<int>>& hash_index,
	ReplayLibrary& replay_library, FolderWatcher& folder_watcher, SyncEngine* syncEngine, UpdateChecker* updateChecker,
	HWND appWindow)
{
	s_syncEnginePtr = syncEngine;
	s_folderWatcherPtr = &folder_watcher;

	// First-launch setup wizard (blocks everything until complete)
	{
		static bool s_setupDone = !SetupConfig::IsFirstLaunch();
		if (!s_setupDone)
		{
			if (draw_setup_wizard())
			{
				s_setupDone = true;

				// Trigger match folder scan now that the wizard has set the path
				if (!GuiGlobalConstants::saved_match_data_folder_path.empty())
				{
					std::filesystem::path mf(GuiGlobalConstants::saved_match_data_folder_path);
					if (std::filesystem::exists(mf) && std::filesystem::is_directory(mf))
					{
						replay_library.SetMatchDataFolder(GuiGlobalConstants::saved_match_data_folder_path);
						replay_library.ScanFolder();
						folder_watcher.Start(GuiGlobalConstants::saved_match_data_folder_path, []{});
					}
				}
			}
			else
				return;
		}
	}

	{
		static bool s_loadingScreenDone = false;
		if (!s_loadingScreenDone)
		{
			LoadingProgress lp;
			lp.dat_path_is_set = gw_dat_path_set;

			if (gw_dat_path_set && dat_managers.count(0) > 0 && dat_managers[0])
			{
				auto& dm = dat_managers[0];
				if (dm->m_initialization_state == InitializationState::Completed)
				{
					lp.dat_files_read  = dm->get_num_files();
					lp.dat_files_total = dm->get_num_files();
				}
				else if (dm->m_initialization_state == InitializationState::Started)
				{
					lp.dat_files_total = dm->get_num_files();
					lp.dat_files_read  = dm->get_num_files_type_read();
				}
			}
			if (replay_library.IsLoaded())
				lp.match_count = replay_library.GetMatchCount();

			// Build update info for loading screen overlay
			UpdateInfo updateInfo;
			if (updateChecker && updateChecker->HasUpdate())
			{
				updateInfo.available = true;
				updateInfo.currentVersion = GWO_VERSION;
				updateInfo.latestVersion = updateChecker->GetLatestVersion();
				updateInfo.releaseUrl = updateChecker->GetReleaseUrl();
				updateInfo.repo = "MC92-hash/GuildWarsObserver";
				updateInfo.checker = updateChecker;
				// Must be the real main window. GetActiveWindow() returns the calling
				// thread's active window, which is NULL whenever the app is not in the
				// foreground -- and alt-tabbing away during a 100 MB download is the
				// normal thing to do. ApplyAndRestart would then PostMessage(NULL, ...),
				// the app would never close, and the already-spawned updater batch would
				// poll for an exit that only came whenever the user next quit.
				updateInfo.appWindow = appWindow;
			}

			if (draw_first_launch(lp, updateInfo.available ? &updateInfo : nullptr))
			{
				s_loadingScreenDone = true;
				RunLog::Line("loading screen: finished (dat %d/%d file(s), %d match(es) in the library)",
				             lp.dat_files_read, lp.dat_files_total, lp.match_count);
				g_loadingScreenDone = true;
			}
			else
				return;
		}
	}

	int initial_dat_manager_to_show = dat_manager_to_show;

	// Utility menus are drawn inside the shared application header.
	auto drawHeaderMenus = [&]() {
		const bool menusOpen = app_navigation::BeginMenus();
		if (menusOpen) {
			if (ImGui::BeginMenu("File")) {
				if (ImGui::MenuItem("Settings...")) {
					s_settingsOpen = true;
				}
				ImGui::Separator();
				if (ImGui::MenuItem("Exit")) {
					PostQuitMessage(0);
				}
				ImGui::EndMenu();
			}
			if (GuiGlobalConstants::IsDeveloperMode() && ImGui::BeginMenu("Debug")) {
				if (ImGui::MenuItem("Match Metadata", NULL, &GuiGlobalConstants::is_debug_match_metadata_open)) {
					GuiGlobalConstants::SaveSettings();
				}
				if (ImGui::BeginMenu("Simulate Update")) {
					if (ImGui::MenuItem("Update Available"))
						g_debugSimulateUpdateState = UpdateChecker::State::UpdateAvailable;
					if (ImGui::MenuItem("Downloading (40%)"))
						g_debugSimulateUpdateState = UpdateChecker::State::Downloading;
					if (ImGui::MenuItem("Ready to Install"))
						g_debugSimulateUpdateState = UpdateChecker::State::ReadyToInstall;
					if (ImGui::MenuItem("Error"))
						g_debugSimulateUpdateState = UpdateChecker::State::Error;
					if (ImGui::MenuItem("Checking..."))
						g_debugSimulateUpdateState = UpdateChecker::State::Checking;
					ImGui::Separator();
					if (ImGui::MenuItem("Full Test (Copy & Restart)"))
						g_debugFullUpdateTest = true;
					ImGui::EndMenu();
				}
				if (ImGui::BeginMenu("Responsive Test Mode")) {
					struct Preset { const char* label; int w; int h; };
					static const Preset presets[] = {
						{ " 800 x  600", 800, 600 },
						{ "1024 x  768", 1024, 768 },
						{ "1366 x  768", 1366, 768 },
						{ "1600 x  900", 1600, 900 },
						{ "1920 x 1080", 1920, 1080 },
						{ "2560 x 1440", 2560, 1440 },
					};
					for (const auto& p : presets) {
						if (ImGui::MenuItem(p.label)) {
							HWND hw = FindWindowW(L"GuildWarsObserverWindowClass", nullptr);
							if (hw) {
								RECT rc = { 0, 0, (LONG)p.w, (LONG)p.h };
								AdjustWindowRectEx(&rc, GetWindowLong(hw, GWL_STYLE), TRUE, GetWindowLong(hw, GWL_EXSTYLE));
								SetWindowPos(hw, nullptr, 0, 0,
									rc.right - rc.left, rc.bottom - rc.top,
									SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
								ShowWindow(hw, SW_RESTORE);
							}
						}
					}
					ImGui::EndMenu();
				}
				ImGui::EndMenu();
			}
			if (ImGui::BeginMenu("Help")) {
				if (ImGui::MenuItem("Check for Updates"))
					g_checkForUpdatesRequested = true;
				// The discovery tour, again: the Library page only (the legacy layout has none).
				const bool tourPage = GuiGlobalConstants::replay_library_legacy == 0;
				if (ImGui::MenuItem("Take the tour again", nullptr, false, tourPage)) {
					GuiGlobalConstants::app_screen = AppScreen::Library;
					replay_browser_set_scout_mode(false);
					tour::Start(tour::Tour::Library);
				}
				if (!tourPage && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
					ImGui::SetTooltip("The tour shows the Library page: Settings > Browser > Library page");
				ImGui::Separator();
				if (ImGui::MenuItem("Licence & Credits"))
					s_licenceModalOpen = true;
				ImGui::EndMenu();
			}
		}
		app_navigation::EndMenus(menusOpen);
	};

	// DAT file missing notification bar
	if (!s_settingsOpen && gw_dat_path_set &&
		!SetupConfig::dat_file_path.empty() &&
		!std::filesystem::exists(SetupConfig::dat_file_path))
	{
		ImVec2 display = ImGui::GetIO().DisplaySize;
		float barH = 28.f;
		ImGui::SetNextWindowPos(ImVec2(0, GuiGlobalConstants::ContentTop()));
		ImGui::SetNextWindowSize(ImVec2(display.x, barH));
		ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.55f, 0.35f, 0.05f, 0.95f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12, 4));
		if (ImGui::Begin("##DatMissingBar", nullptr,
			ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNav))
		{
			ImGui::Text("DAT file not found at saved path.");
			ImGui::SameLine();
			if (ImGui::SmallButton("Update Path"))
				s_settingsOpen = true;
		}
		ImGui::End();
		ImGui::PopStyleVar();
		ImGui::PopStyleColor();
	}

	const auto& initialization_state = dat_managers[dat_manager_to_show]->m_initialization_state;
	const auto& dat_files_read = dat_managers[dat_manager_to_show]->get_num_files_type_read();
	const auto& dat_total_files = dat_managers[dat_manager_to_show]->get_num_files();

	if (initialization_state == InitializationState::Started)
	{
		draw_dat_load_progress_bar(dat_files_read, dat_total_files);
	}

	// Check folder watcher for new match files. Rescanned off the main thread (the scan parses
	// every match folder); MapBrowser::Tick merges the result when it lands.
	if (folder_watcher.HasPendingRefresh() && replay_library.IsLoaded())
		replay_library.RequestRescanAsync();

	// THE RIBBON [2026-09-30], and the tool it asks for. The Wardrobe is never switched off from
	// outside: it is asked to leave, closes its visit itself (drafts written, scene released) and
	// answers false, and only then does the Library, Scout or Meta comes in.
	static AppTab s_afterWardrobe = AppTab::None;
	{
		if (GuiGlobalConstants::IsDeveloperMode())
			meta_module_selftest_frame();
#if GWO_DEVELOPER
		trials_module_selftest_frame();
#endif
		const AppTab current = GuiGlobalConstants::app_screen == AppScreen::Wardrobe ? AppTab::Wardrobe
			: GuiGlobalConstants::app_screen == AppScreen::Meta ? AppTab::Meta
			: GuiGlobalConstants::app_screen == AppScreen::Trials ? AppTab::Trials
			: (replay_browser_scout_mode() ? AppTab::Scout : AppTab::Library);
		const AppTab clicked = draw_app_ribbon(current);
		drawHeaderMenus();
		if (clicked != AppTab::None && clicked != current)
		{
#if GWO_DEVELOPER
			// Leaving Trials closes its arena window.
			if (current == AppTab::Trials)
				trials_module_leave();
#endif
			if (current == AppTab::Wardrobe)
			{
				s_afterWardrobe = clicked;
				request_wardrobe_leave();
			}
			else if (clicked == AppTab::Wardrobe)
			{
				GuiGlobalConstants::app_screen = AppScreen::Wardrobe;
			}
			else if (clicked == AppTab::Meta)
			{
				GuiGlobalConstants::app_screen = AppScreen::Meta;
				// The click focused the ribbon; the arrow keys belong to the table.
				ImGui::SetWindowFocus("##meta_module");
			}
			else if (clicked == AppTab::Trials)
			{
				GuiGlobalConstants::app_screen = AppScreen::Trials;
				ImGui::SetWindowFocus("##trials_module");
			}
			else
			{
				GuiGlobalConstants::app_screen = AppScreen::Library;
				replay_browser_set_scout_mode(clicked == AppTab::Scout);
				// The click focused the ribbon; the keyboard goes back to the screen.
				ImGui::SetWindowFocus("##replay_browser");
			}
		}
	}

	// THE APP SWITCH. The Library, Meta and the Wardrobe are siblings: exactly one of them owns the
	// window below the ribbon on any frame. The Wardrobe answers false on the frame it has left -
	// asked by the ribbon, or by Esc from its top screen - and has no way back of its own to show
	// (nullptr): the ribbon is that.
	if (GuiGlobalConstants::app_screen == AppScreen::Wardrobe)
	{
		// [2026-09-30] Still getting ready - its first frames read the catalogue and the scene, and
		// block the loop for seconds: the hourglass, raised before the frame so it is up while they
		// run (MapBrowser keeps it up between the frames).
		bool stay = true;
		if (wardrobe_app_busy())
		{
			ScopedWaitCursor hourglass;
			stay = draw_wardrobe_app(dat_managers[dat_manager_to_show].get(), map_renderer, &hash_index, nullptr);
		}
		else
		{
			stay = draw_wardrobe_app(dat_managers[dat_manager_to_show].get(), map_renderer, &hash_index, nullptr);
		}
		if (!stay)
		{
			GuiGlobalConstants::app_screen = s_afterWardrobe == AppTab::Meta ? AppScreen::Meta
				: s_afterWardrobe == AppTab::Trials ? AppScreen::Trials : AppScreen::Library;
			if (s_afterWardrobe == AppTab::Meta)
				ImGui::SetWindowFocus("##meta_module");
			if (s_afterWardrobe == AppTab::Library || s_afterWardrobe == AppTab::Scout)
				replay_browser_set_scout_mode(s_afterWardrobe == AppTab::Scout);
			s_afterWardrobe = AppTab::None;
		}
	}
	else if (GuiGlobalConstants::app_screen == AppScreen::Meta)
	{
		draw_meta_module(replay_library);
	}
#if GWO_DEVELOPER
	else if (GuiGlobalConstants::app_screen == AppScreen::Trials)
	{
		draw_trials_module();
	}
#endif
	else
	{
		// Replay browser (available regardless of DAT state)
		draw_replay_browser(replay_library);
	}

	// A screen that is not this one has asked for Settings (the Wardrobe's "Locate Guild Wars").
	if (GuiGlobalConstants::request_open_settings)
	{
		GuiGlobalConstants::request_open_settings = false;
		s_settingsOpen = true;
	}

	// Debug panels (available regardless of DAT state)
	draw_debug_match_metadata_panel(replay_library);

	// Settings window
	draw_settings_window();

	// Help menu modals
	draw_licence_modal(&s_licenceModalOpen);

	// The discovery tour, last: over everything on the Library page (ui/DiscoveryTour.h).
	{
		tour::Host host;
		host.tour = tour::Tour::Library;
		host.onScreen = GuiGlobalConstants::app_screen == AppScreen::Library && !replay_browser_scout_mode() &&
			GuiGlobalConstants::replay_library_legacy == 0 && (!s_settingsOpen || s_settingsByTour) && !s_licenceModalOpen;
		host.titleFont = ui::DisplayFont(18.f * std::max(1.f, ImGui::GetFontSize() / 15.f), kDisplayUiBold);
		tour::Frame(host);
	}

	dat_manager_to_show_changed = dat_manager_to_show != initial_dat_manager_to_show;
}
