//==============================================================
// 1. Includes / globals / file-local state
//==============================================================
#include "stdafx.h"
#include "analyzeFP.hpp"
#include "JsonConfigLoader.h"
#include "PluginConfig.h"
#include "Utils.h"
#include "Log.h"
#include "VersionInfo.h"
#include "TimeWindow.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

//==============================================================
// 2. File-local utility helpers
//==============================================================
namespace
{
	bool autoLoad = false;
	bool fileLoad = false;
	bool apiUpdated = false;
	bool is_initialised = false;

	std::mutex checks_disabled_mtx_;
	std::unordered_set<std::string> checks_disabled_callsigns_;

	std::mutex controller_override_mtx_;
	std::unordered_set<std::string> controller_override_callsigns_;


	int relCount = 0;

	PluginConfig plugin_config_;

	vector<int> timedata;
	vector<int> lastupdate;

	// Track connection transitions independently of controller callsign.
	enum class SessionState {
		Disconnected,
		Connected
	};

	SessionState session_state_{ SessionState::Disconnected };

	struct CurlStopCtx {
		std::stop_token st;
	};

	static int CurlXferInfo(void* clientp,
		curl_off_t /*dltotal*/, curl_off_t /*dlnow*/,
		curl_off_t /*ultotal*/, curl_off_t /*ulnow*/)
	{
		auto* ctx = static_cast<CurlStopCtx*>(clientp);
		return ctx->st.stop_requested() ? 1 : 0; // non-zero aborts transfer
	}

	//Stores output of HTTP request in string
	static size_t curlCallback(void* contents, size_t size, size_t
		nmemb, void* outString)
	{
		static_cast<std::string*>(outString)->append(
			reinterpret_cast<char*>(contents), size * nmemb);
		return size * nmemb;
	}

	//Gets path to current directory
	static std::string GetPath()
	{
		char DllPathFile[_MAX_PATH];
		GetModuleFileNameA(HINSTANCE(&__ImageBase), DllPathFile,
			sizeof(DllPathFile));
		std::string path = DllPathFile;
		path.resize(path.size() - strlen(PLUGIN_FILE.c_str()));
		return path;
	}

	const rapidjson::Value* FindMemberValue(
		const rapidjson::Value& obj,
		const char* name)noexcept
	{
		if (!obj.IsObject()) return nullptr;
		auto it = obj.FindMember(name);
		if (it == obj.MemberEnd()) return nullptr;
		return &it->value;
	}

	inline const rapidjson::Value* FindMemberValue(
		const rapidjson::Value& obj, 
		const std::string& name)noexcept
	{
		return FindMemberValue(obj, name.c_str());
	}

	const rapidjson::Value* FindArrayMember(
		const rapidjson::Value& obj, 
		const char* name)noexcept
	{
		const auto* v = FindMemberValue(obj, name);
		return (v && v->IsArray()) ? v : nullptr;
	}

	static bool GetIntMember(
		const rapidjson::Value& obj, 
		const char* name, 
		int& out) noexcept
	{
		const auto* v = FindMemberValue(obj, name);
		if (!v || !v->IsInt()) return false;
		out = v->GetInt();
		return true;
	}

	std::optional<std::vector<int>> ParseVersionVector_(const std::string& text)
	{
		const auto parts = split(text, '.');
		if (parts.empty() || parts.size() > 4) {
			return std::nullopt;
		}

		std::vector<int> out(4, 0);
		for (size_t i = 0; i < parts.size(); ++i) {
			if (parts[i].empty() ||
				!std::all_of(parts[i].begin(), parts[i].end(),
					[](unsigned char ch) { return std::isdigit(ch) != 0; })) {
				return std::nullopt;
			}

			out[i] = std::stoi(parts[i]);
		}

		return out;
	}

	std::vector<int> NormaliseVersionVector_(const std::vector<int>& values)
	{
		std::vector<int> out(3, 0);
		for (size_t i = 0; i < std::min<size_t>(3, values.size()); ++i) {
			out[i] = values[i];
		}
		return out;
	}

	int CompareVersionVectors_(
		const std::vector<int>& lhs,
		const std::vector<int>& rhs)
	{
		for (size_t i = 0; i < 3; ++i) {
			if (lhs[i] < rhs[i]) return -1;
			if (lhs[i] > rhs[i]) return 1;
		}
		return 0;
	}

	std::string JoinStringArray(const rapidjson::Value* arr, const std::string& sep)
	{
		if (!arr || !arr->IsArray()) return "";
		std::string out;
		bool first = true;
		for (const auto& item : arr->GetArray()) {
			if (!item.IsString()) continue;
			if (!first) out += sep;
			out += item.GetString();
			first = false;
		}
		return out;
	}

	bool ArrayContainsStringPrefixMatch(const rapidjson::Value& arr, const std::string& value)
	{
		if (!arr.IsArray()) return false;
		for (const auto& item : arr.GetArray()) {
			if (item.IsString() && startsWith(item.GetString(),
				value.c_str())) {
				return true;
			}
		}
		return false;
	}

	bool LooksLikeSpeedLevelSuffix_(std::string_view s)
	{
		// Accept common ICAO change annotations after "/"
		// Examples:
		//   /F350
		//   /N0450F350
		//   /M082F330
		//   /A080
		//   /K0450S1130
		//
		// We deliberately keep this permissive:
		// if it begins with a valid speed/level designator, treat it as
		// a suffix to strip for validation purposes.

		if (s.empty()) {
			return false;
		}

		switch (s.front()) {
		case 'N': // knots true airspeed
		case 'K': // km/h
		case 'M': // mach
		case 'F': // flight level
		case 'A': // altitude 100s ft
		case 'S': // metric level
			return true;
		default:
			return false;
		}
	}

	std::string StripRouteTokenSuffixForValidation_(std::string token)
	{
		const auto slash = token.find('/');
		if (slash == std::string::npos) {
			return token;
		}

		// Only strip when the part after "/" looks like speed/level data.
		// This avoids removing "/" from anything unexpected.
		const std::string_view suffix(token.c_str() + slash + 1, token.size() - slash - 1);
		if (!LooksLikeSpeedLevelSuffix_(suffix)) {
			return token;
		}

		token.erase(slash);
		return token;
	}

	std::vector<std::string> BuildValidationRoutePoints_(
		const std::vector<std::string>& route_points)
	{
		std::vector<std::string> out;
		out.reserve(route_points.size());

		for (const auto& raw : route_points) {
			if (raw.empty()) {
				continue;
			}

			std::string cleaned = StripRouteTokenSuffixForValidation_(raw);
			if (!cleaned.empty()) {
				out.push_back(std::move(cleaned));
			}
		}

		return out;
	}

	std::string TruncateForDisplay_(
		const std::string& text, 
		std::size_t max_len)
	{
		if (text.size() <= max_len) {
			return text;
		}

		if (max_len <= 3) {
			return text.substr(0, max_len);
		}

		return text.substr(0, max_len - 3) + "...";
	}

	std::string ExtractPbnFromRemarks(std::string remarks)
	{
		std::transform(remarks.begin(), remarks.end(), remarks.begin(),
			[](unsigned char c)
			{
				return static_cast<char>(std::toupper(c));
			});

		constexpr std::string_view key = "PBN/";

		const size_t pos = remarks.find(key);

		if (pos == std::string::npos)
			return {};

		const size_t start = pos + key.size();

		size_t end = remarks.find(' ', start);

		if (end == std::string::npos)
			end = remarks.size();

		return remarks.substr(start, end - start);
	}

	bool HasRnav1FromPbn(const std::string& pbn)
	{
		return pbn.find("D1") != std::string::npos ||
			pbn.find("D2") != std::string::npos ||
			pbn.find("D3") != std::string::npos ||
			pbn.find("D4") != std::string::npos;
	}

	std::string NormaliseEobt_(std::string eobt)
	{
		eobt.erase(
			std::remove_if(
				eobt.begin(),
				eobt.end(),
				[](unsigned char ch) { return !std::isdigit(ch); }),
			eobt.end());

		if (eobt.empty()) {
			return {};
		}

		if (eobt.size() < 4) {
			eobt.insert(eobt.begin(), 4 - eobt.size(), '0');
		}

		return eobt;
	}

	bool LooksLikeSidDesignator_(const std::string& token)
	{
		// Examples:
		// SONEX1Y
		// LISTO2S
		// SANBA1Y
		//
		// Also permits an optional runway suffix:
		// SONEX1Y/23L
		static const std::regex sid_re(
			R"(^[A-Z]{2,5}[0-9][A-Z](\/[0-9]{2}[LCR]?)?$)");

		return std::regex_match(token, sid_re);
	}

} // end namespace


// Diagnostic helpers must never change validation or cleanup control flow.
CVFPCPlugin::AirportValidationData::~AirportValidationData() noexcept
{
	try {
		LOG_INFO("Airport snapshot releasing: id={} airport='{}' source='{}' dom_used_bytes={} dom_capacity_bytes={} (before document destruction)",
			snapshot_id, requested_airport, load_source,
			airport_json.GetAllocator().Size(), airport_json.GetAllocator().Capacity());
	}
	catch (...) {}
}

void CVFPCPlugin::PublishAirportSnapshot_(
	std::shared_ptr<const AirportValidationData> next, const char* reason) noexcept
{
	try {
		std::lock_guard<std::mutex> g(active_mtx_);
		if (next) {
			if (!std::binary_search(departure_airports_.begin(), departure_airports_.end(), next->requested_airport)) return;
			LOG_INFO("Airport snapshot published: id={} airport='{}' source='{}' reason='{}'",
				next->snapshot_id, next->requested_airport, next->load_source, reason);
			airport_snapshots_[next->requested_airport] = std::move(next);
		}
		else {
			LOG_INFO("Airport snapshots cleared: count={} reason='{}'", airport_snapshots_.size(), reason);
			airport_snapshots_.clear();
		}
	}
	catch (...) {}
}

bool CVFPCPlugin::IsAirwayToken_(const std::string& token)
{
	// Allow common ATS route designators:
	// L151, UL151, N859, UN859, M605, UM605, Q63, UQ63, etc.
	static const std::regex airway_re(R"(^U?[A-Z]{1,2}\d{1,4}[A-Z]?$)");
	return std::regex_match(token, airway_re);
}

std::string CVFPCPlugin::StripUpperAirwayPrefix_(const std::string& token)
{
	if (token.size() >= 2 && token[0] == 'U' && std::isalpha(static_cast<unsigned char>(token[1]))) {
		return token.substr(1);
	}

	return token;
}

bool CVFPCPlugin::IsUpperLowerAirwayEquivalent_(
	const std::string& expected,
	const std::string& filed)
{
	if (expected == filed) {
		return false; // exact match, not a warning case
	}

	if (!IsAirwayToken_(expected) || !IsAirwayToken_(filed)) {
		return false;
	}

	return StripUpperAirwayPrefix_(expected) ==
		StripUpperAirwayPrefix_(filed);
}

bool CVFPCPlugin::RouteTokenMatchesStrictOrAirwayEquivalent_(
	const std::string& expected,
	const std::string& filed,
	std::vector<std::string>* warnings)
{
	if (expected == filed) {
		return true;
	}

	if (IsUpperLowerAirwayEquivalent_(expected, filed)) {
		if (warnings) {
			warnings->push_back(
				fmt::format("Airway level mismatch: filed {}, expected {}.",
					filed, expected));
		}

		return true;
	}

	return false;
}

//==============================================================
// 3. Construction / destruction / basic console helpers
//==============================================================
CVFPCPlugin::CVFPCPlugin(void) :CPlugIn(EuroScopePlugIn::COMPATIBILITY_CODE,
	VFPC_PLUGIN_NAME,
	VFPC_VERSION_STR,
	VFPC_COMPANY_NAME,
	VFPC_COPYRIGHT_TEXT)
{
	validVersion = true; //Reset in first timer call
	autoLoad = true;
	fileLoad = false; // Reset counters
	relCount = 0;
	timedata = { 0, 0, 0, 0, 0, 0 }; // 0 = Year, 1 = Month, 2 = Day, 3 = Hour, 4 = Minute, 5 = Day of Week
	lastupdate = { 0, 0, 0, 0, 0 }; // 0 = Year, 1 = Month, 2 = Day, 3 = Hour, 4 = Minute

	// Register TAG and Function Menu.
	RegisterTagItemType("VFPC", TAG_ITEM_CHECKFP);
	RegisterTagItemFunction("Options", TAG_FUNC_CHECKFP_MENU);

	vector<string> installed = split(VFPC_VERSION_STR, '.');

	thisVersion = (int*)calloc(installed.size(), sizeof(int));
	for (size_t i = 0; i < installed.size(); i++) {
		thisVersion[i] = stoi(installed[i]);
	}

	std::string path = GetPath();
	if (!InitialiseConfig(path + kConfigFileName, plugin_config_)) {
		SendToConsole(vfpc::urgent, "Configuration file error.");
		return;
	}

	if (plugin_config_.defaulted_settings_count > 0) {
		SendToConsole(vfpc::urgent,
			"Config warning: {} setting(s) defaulted. "
			"Use '.vfpc config' for details.",
			plugin_config_.defaulted_settings_count);
	}

	if (plugin_config_.unknown_keys_count > 0) {
		SendToConsole(vfpc::urgent,
			"Config warning: {} unrecognised setting(s) ignored. "
			"Use '.vfpc config' for details.",
			plugin_config_.unknown_keys_count);
	}

	if (!InitializeLogging(plugin_config_)) {
		SendToConsole(vfpc::urgent, "Error initializing logging, logging disabled.");
		return;
	}

	LogConfiguration(plugin_config_);

	// Start async version check (non-blocking)
	StartVersionCheckAsync();

	SendToConsole("Plugin Version: {} Loaded. {}", VFPC_DISPLAY_VERSION, PLUGIN_WELCOME_MESSAGE);

	is_initialised = true;
	return;
}

CVFPCPlugin::~CVFPCPlugin()
{
	// Stop notification production before cancellation can produce further diagnostics.
	worker_notifications_.Close();
	LOG_DEBUG("Stopping version thread ....");
	if (version_thread_.joinable())
		version_thread_.request_stop();

	LOG_DEBUG("Stopping airport worker thread ....");
	if (airport_thread_.joinable())
		airport_thread_.request_stop();

	// Request all stops before waiting. Workers must finish while their
	// state and logging are still available, and before snapshots are released.
	if (airport_thread_.joinable())
		airport_thread_.join();
	if (version_thread_.joinable())
		version_thread_.join();
	// No UI flush during unload. Workers are joined while queue/logging still live.
	worker_notifications_.Discard();
	try {
		const auto stats = worker_notifications_.Stats();
		if (stats.rejected || stats.failed || stats.delivery_failed || stats.discarded || stats.closed)
			LOG_WARN("Worker notifications at shutdown: rejected_batches={} failures={} delivery_failures={} discarded_lines={} closed_batches={}",
				stats.rejected, stats.failed, stats.delivery_failed, stats.discarded, stats.closed);
	}
	catch (...) {} // Loss reporting must not break teardown or recurse into the queue.

	{
		std::lock_guard lk(pending_mtx_);
		pending_snapshots_.clear();
		pending_failures_.clear();
		pending_ready_.store(false, std::memory_order_release);
	}
	PublishAirportSnapshot_(nullptr, "plugin shutdown");

	if (thisVersion) {
		free(thisVersion);
		thisVersion = nullptr;
	}

	LOG_INFO("Plugin logging shutting down ....");
	if (auto logger = spdlog::get(VFPC_LOGGER_NAME))
		logger->flush();
	spdlog::shutdown();
}

void CVFPCPlugin::SendToConsole(const char* msg, bool urgent)
{
	DisplayUserMessage("VFPC", VFPC_LOGGER_NAME, msg,
		false, true, urgent, urgent,
		false);
}

// Deliver without queue locks. No worker calls this SDK-facing helper.
void CVFPCPlugin::DrainWorkerNotifications_() noexcept
{
	worker_notifications_.Drain([this](const char* text, bool urgent) {
		if (text == vfpc::WorkerNotificationQueue::OverflowMessage) {
			try {
				const auto stats = worker_notifications_.Stats();
				LOG_WARN("Worker notification loss: rejected_batches={} failures={}", stats.rejected, stats.failed);
			}
			catch (...) {}
		}
		SendToConsole(text, urgent);
	});
}

void CVFPCPlugin::ApplyTagDisplayFromResult_(const ValidationResult& result,
	char sItemString[16],
	int* pColorCode,
	COLORREF* pRGB) const
{
	const std::string item = result.itemString.empty() ? "ERR" : result.itemString;
	strncpy_s(sItemString, 16, item.c_str(), _TRUNCATE);

	// Tell EuroScope to use the RGB colour, if required by the SDK.
	if (pColorCode) {
		*pColorCode = EuroScopePlugIn::TAG_COLOR_RGB_DEFINED; // use the correct SDK	constant here
	}
	if (!pRGB) {
		return;
	}
	// Set color in departure list by mnemonic.
	if (item == "OK!") {
		*pRGB = plugin_config_.TAG_GREEN;
		return;
	}
	if (item == "VFR" || item == "OFF") {
		*pRGB = plugin_config_.TAG_GREY;
		return;
	}
	if (item == "WRN" || item == "PDG") {
		*pRGB = plugin_config_.TAG_YELLOW;

		return;
	}
	if (item == "RST") {
		*pRGB = (result.status == ValidationStatus::Failed)
			? plugin_config_.TAG_RED
			: plugin_config_.TAG_AMBER;
		return;
	}
	// Inconclusive validation requires controller investigation,
	// but does not establish that the flight plan is invalid.
	if (item == "INC" ||
		item == "LVL" ||
		item == "OER" ||
		item == "SFX") {

		*pRGB = plugin_config_.TAG_AMBER;
		return;
	}
	if (item == "ERR" ||
		item == "INV" ||
		item == "BAN" || 
		item == "SYN" || 
		item == "SID" || 
		item ==	"DST" ||
		item == "XIT" ||
		item == "RTE") {
		*pRGB = plugin_config_.TAG_RED;
		return;
	}
	else {
		*pRGB = RGB(255, 255, 255); // Default to white for unknown statuses
	}
}

// Report the stored validation reason: NotChecked includes both out-of-scope
// and non-IFR flights. Reporting must not reclassify either flight's eligibility.
void CVFPCPlugin::OutputValidationResultToConsole_(const ValidationResult& result, 
	ResultsView view)
{
	auto text = [&](ValidationField field) -> const std::string& {
		return (view == ResultsView::Full)
			? result.fields[field].full
			: result.fields[field].summary;
		};

	if (view == ResultsView::Full) {
		SendToConsole("{} {}", text(VF_CALLSIGN), result.itemString);
		SendToConsole("Origin: {}", text(VF_ORIGIN));
		SendToConsole("SID: {}", text(VF_SID));
		SendToConsole("Destination: {}", text(VF_DESTINATION));
		SendToConsole("Exit Point: {}", text(VF_EXIT_POINT));
		SendToConsole("Route: {}", text(VF_ROUTE));
		SendToConsole("Level: {}", text(VF_MIN_MAX));
		SendToConsole("Odd/Even: {}", text(VF_ODD_EVEN));
		SendToConsole("Suffix: {}", text(VF_SUFFIX));
		SendToConsole("Restrictions: {}", text(VF_RESTRICTIONS));
		SendToConsole("Warnings: {}", text(VF_WARNINGS));
		SendToConsole("Bans: {}", text(VF_BANS));
		SendToConsole("Syntax: {}", text(VF_SYNTAX));
		SendToConsole("Status: {}", text(VF_STATUS));
		return;
	}

	const std::string callsign =
		!result.fields[VF_CALLSIGN].summary.empty()
		? result.fields[VF_CALLSIGN].summary
		: "UNKNOWN";

	SendToConsole("{} {}", callsign, SummaryHeadingFromMnemonic_(result.itemString));

	switch (result.status) {
	case ValidationStatus::Inconclusive:
		// Report the reason and conditional advice without implying
		// that the flight plan has passed with a warning.
		SendToConsole("Validation: {}", SummaryDetail_(result, VF_WARNINGS));
		break;

	case ValidationStatus::Passed:
	{
		// A passed flight plan can still carry an advisory restriction.
		// Report it explicitly rather than displaying "All checks passed"
		// without explaining the amber RST tag.
		const bool has_restriction_advice =
			result.itemString == "RST" &&
			FieldNeedsAttention_(result, VF_RESTRICTIONS);

		if (has_restriction_advice) {
			SendToConsole("Restrictions: {}",
				SummaryDetail_(result, VF_RESTRICTIONS));
		}

		// Report any additional warnings independently of restrictions.
		if (FieldNeedsAttention_(result, VF_WARNINGS)) {
			SendToConsole("Warning: {}",
				SummaryDetail_(result, VF_WARNINGS));
		}
		else if (!has_restriction_advice) {
			SendToConsole("All checks passed");
		}

		break;
	}

	case ValidationStatus::Failed:
	{
		if (result.itemString == "INV" && FieldNeedsAttention_(result, VF_WARNINGS)) {
			SendToConsole("Validation: {}", SummaryDetail_(result, VF_WARNINGS));
			break;
		}

		const std::vector<std::pair<ValidationField, std::string>> priority = {
			{ VF_SYNTAX,       "Syntax" },
			{ VF_BANS,         "Ban" },
			{ VF_SID,          "SID" },
			{ VF_DESTINATION,  "Destination" },
			{ VF_EXIT_POINT,   "Exit Point" },
			{ VF_ROUTE,        "Route" },
			{ VF_MIN_MAX,      "Level" },
			{ VF_ODD_EVEN,     "Odd/Even" },
			{ VF_SUFFIX,       "Suffix" },
			{ VF_RESTRICTIONS, "Restrictions" },
			{ VF_WARNINGS,     "Warning" }
		};

		for (const auto& [field, label] : priority) {
			const std::string detail = SummaryDetail_(result, field);
			if (!detail.empty()) {
				SendToConsole("{}: {}", label, detail);
				return;
			}
		}

		SendToConsole(vfpc::urgent,"FAIL: Validation error");
		break;
	}

	case ValidationStatus::Pending:
		SendToConsole("Validation pending");
		SendToConsole("Airport data loading");
		break;

	case ValidationStatus::NotChecked:
		SendToConsole("Not checked");
		if (result.itemString == "OFF") {
			// The validator already records why the origin is outside scope.
			// Do not call an excluded IFR flight VFR merely because it was skipped.
			const auto& reason = result.fields[VF_ORIGIN].full;
			SendToConsole("{}", IsUsefulSummaryText_(reason)
				? reason : "Origin is outside the selected controller scope.");
		}
		else {
			SendToConsole("Flight plan is VFR");
		}
		break;

	default:
		SendToConsole(vfpc::urgent, "Validation error");
		break;
	}
}

std::string CVFPCPlugin::CompactFieldName_(ValidationField field) const
{
	switch (field) {
	case VF_SID: return "SID";
	case VF_DESTINATION: return "DEST";
	case VF_EXIT_POINT: return "EXIT";
	case VF_ROUTE: return "RTE";
	case VF_MIN_MAX: return "LVL";
	case VF_ODD_EVEN: return "OER";
	case VF_SUFFIX: return "SFX";
	case VF_RESTRICTIONS: return "RSTR";
	case VF_WARNINGS: return "WARN";
	case VF_BANS: return "BAN";
	case VF_SYNTAX: return "SYN";
	default: return "";
	}
}

bool CVFPCPlugin::FieldNeedsAttention_(const ValidationResult& result, ValidationField field) const
{
	const std::string& s = result.fields[field].summary;
	return !s.empty() &&
		s != "-" &&
		s != "OK" &&
		s != "Passed" &&
		s != "No Warnings." &&
		s != "No Route Ban." &&
		s != "Not Checked";
}

std::string CVFPCPlugin::TagMnemonicFromResult_(const ValidationResult& result) const
{
	if (result.status == ValidationStatus::Pending) {
		return "PDG";
	}
	if (result.status == ValidationStatus::NotChecked) {
		// Preserve scope exclusion through cache/log formatting. The flight-rules
		// gate separately supplies VFR for eligible non-IFR plans.
		return result.itemString == "OFF" ? "OFF" : "VFR";
	}
	// Distinguish an unconfirmed validation outcome from a
	// successfully validated flight plan containing advice.
	if (result.status == ValidationStatus::Inconclusive) return "INC";
	if (result.status == ValidationStatus::Failed && result.itemString == "ERR") return "ERR";
	if (result.status == ValidationStatus::Failed && result.itemString == "INV") return "INV";
	// Priority order: most important / most actionable first
	if (FieldNeedsAttention_(result, VF_SYNTAX)) return "SYN";
	if (FieldNeedsAttention_(result, VF_BANS)) return "BAN";
	if (FieldNeedsAttention_(result, VF_SID)) return "SID";
	if (FieldNeedsAttention_(result, VF_DESTINATION)) return "DST";
	if (FieldNeedsAttention_(result, VF_EXIT_POINT)) return "XIT";
	if (FieldNeedsAttention_(result, VF_ROUTE)) return "RTE";
	if (FieldNeedsAttention_(result, VF_MIN_MAX)) return "LVL";
	if (FieldNeedsAttention_(result, VF_ODD_EVEN)) return "OER";
	if (FieldNeedsAttention_(result, VF_SUFFIX)) return "SFX";
	if (FieldNeedsAttention_(result, VF_RESTRICTIONS)) return "RST";
	// Warning only, no hard failure
	if (FieldNeedsAttention_(result, VF_WARNINGS)) return "WRN";
	return "OK!";
}

std::string CVFPCPlugin::SummaryHeadingFromMnemonic_(const std::string& mnemonic) const
{
	if (mnemonic == "SYN") return "SYN - Route Syntax";
	if (mnemonic == "BAN") return "BAN - Route Ban";
	if (mnemonic == "SID") return "SID - SID Validation";
	if (mnemonic == "DST") return "DST - Destination Validation";
	if (mnemonic == "XIT") return "XIT - Exit Point Validation";
	if (mnemonic == "RTE") return "RTE - Route Validation";
	if (mnemonic == "LVL") return "LVL - Flight Level Validation";
	if (mnemonic == "OER") return "OER - Direction Validation";
	if (mnemonic == "SFX") return "SFX - SID Suffix Validation";
	if (mnemonic == "RST") return "RST - Restrictions";
	if (mnemonic == "WRN") return "WRN - Warnings";
	if (mnemonic == "INC") return "INC - Validation Inconclusive";
	if (mnemonic == "PDG") return "PDG - Validation Pending";
	if (mnemonic == "VFR") return "VFR - Not Checked";
	if (mnemonic == "OK!") return "OK! - Validation Passed";
	if (mnemonic == "INV") return "INV - Invalid Flight Plan";

	return mnemonic;
}

bool CVFPCPlugin::ConstraintAllowsDestination_(const rapidjson::Value& cond,
	const std::string& destination) const
{
	if (!cond.IsObject()) {
		return false;
	}

	const auto* dests = FindArrayMember(cond, "dests");
	if (dests && !dests->Empty()) {
		if (destArrayContains(*dests, destination).empty()) {
			return false;
		}
	}

	const auto* noDests = FindArrayMember(cond, "nodests");
	if (noDests && !noDests->Empty()) {
		if (!destArrayContains(*noDests, destination).empty()) {
			return false;
		}
	}

	return true;
}

std::vector<size_t> CVFPCPlugin::FilterRouteSuggestionCandidates_(
	const rapidjson::Value& constraints,
	const std::vector<size_t>& candidates,
	int rfl) const
{
	std::vector<size_t> eligible;
	if (!constraints.IsArray()) return eligible;

	// Start only from constraints that survived destination, exit-point and
	// restriction checks. Empty candidates must stay empty: do not broaden them.
	std::vector<bool> mask(constraints.Size(), false);
	for (size_t idx : candidates) {
		if (idx < constraints.Size() &&
			constraints[static_cast<rapidjson::SizeType>(idx)].IsObject()) {
			mask[idx] = true;
		}
	}

	// Reuse validation rules for unset bounds and RVSM/non-RVSM direction.
	// This mask is local to suggestion output; validation state is unchanged.
	mask = checkMinMax(constraints, rfl, mask);
	mask = checkDirection(constraints, rfl, mask);
	for (size_t idx = 0; idx < mask.size(); ++idx) {
		if (mask[idx]) eligible.push_back(idx);
	}
	return eligible;
}

//==============================================================
// 4. HTTP / JSON / file loading
//==============================================================
bool CVFPCPlugin::webCall(string url, string& out, std::stop_token st)
{
	out.clear();

	LOG_TRACE("Web Call: Initiating call to {}", url);

	CURL* curl = curl_easy_init();
	if (!curl) {
		LOG_ERROR("Web Call: curl_easy_init() failed");
		return false;
	}

	curl_slist* headers = nullptr;
	auto cleanup = [&]() {
		if (headers) {
			curl_slist_free_all(headers);
			headers = nullptr;
		}
		curl_easy_cleanup(curl);
		};

	char errbuf[CURL_ERROR_SIZE]{};
	curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());

	const long total_timeout =
		std::max<long>(1L, static_cast<long>(plugin_config_.timeout_sec));
	const long connect_timeout =
		std::max<long>(1L, std::min<long>(5L, total_timeout));

	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, connect_timeout);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, total_timeout);

	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);

	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER,
		plugin_config_.verify_ssl ? 1L : 0L);
	curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST,
		plugin_config_.verify_ssl ? 2L : 0L);

	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlCallback);


	curl_easy_setopt(curl, CURLOPT_USERAGENT, plugin_config_.user_agent.c_str());

	if (!plugin_config_.header_accept.empty()) {
		headers = curl_slist_append(
			headers,
			("Accept: " + plugin_config_.header_accept).c_str());
	}
	if (!plugin_config_.header_content_type.empty()) {
		headers = curl_slist_append(
			headers,
			("Content-Type: " + plugin_config_.header_content_type).c_str());
	}
	if (headers) {
		curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	}

	CurlStopCtx stopCtx{ st };
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, CurlXferInfo);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &stopCtx);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

	CURLcode result = curl_easy_perform(curl);

	long httpCode = 0;
	curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);

	char* contentType = nullptr;
	curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &contentType);
	std::string contentTypeStr = contentType ? contentType : "(null)";

	cleanup();

	LOG_TRACE("Web Call: HTTP {} Content-Type={} bytes={}",
		httpCode, contentTypeStr, out.size());

	if (st.stop_requested()) {
		LOG_INFO("Web Call: Cancelled call to {}", url);
		return false;
	}

	if (result != CURLE_OK) {
		std::string detail = (errbuf[0] != '\0')
			? errbuf
			: curl_easy_strerror(result);
		LOG_ERROR("Web Call: Call To {} Failed - CURL Error: {} (HTTP Code: {})",
			url, detail, httpCode);
		return false;
	}

	if (httpCode < 200 || httpCode >= 300) {
		LOG_DEBUG("Web Call: Call To {} HTTP: {} Body prefix: {}",
			url, std::to_string(httpCode), out.substr(0, 200));
		return false;
	}

	return true;
}

bool CVFPCPlugin::APICall(const std::string& base_url,
	const std::string& endpoint,
	std::stop_token st,
	rapidjson::Document& out)
{

	std::string url = base_url + endpoint;
	std::string buf;

	// Always reset to a safe value first
	out.SetArray();

	LOG_TRACE("API Call: Calling url: {} endpoint {}...",
		url, endpoint);

	if (!webCall(url, buf, st))
	{
		QueueWorkerNotifications_([&](auto& batch) {
			batch.Add(fmt::format("An error occurred whilst downloading data.The plugin has been disabled."), true);
			batch.Add(fmt::format("Please restart EuroScope to try again. (Note:.vfpc load will NOT work."), true);
		});

		LOG_ERROR("API Call to {} : Failed - No Data Returned", url);

		return false;
	}

	if (st.stop_requested()) {
		LOG_TRACE("API Call To {}: Cancelled before JSON parsing", url);
		return false;
	}

	LOG_TRACE("API Call To {}: Data Retrieved ({} bytes), Parsing JSON...", url, buf.size());

	out.Parse(buf.data(), buf.size());

	if (out.HasParseError()) {
		QueueWorkerNotifications_([&](auto& batch) {
			batch.Add(fmt::format("An error occurred whilst reading data. The plugin will not automatically attempt to reload from the API. "
			"To restart data fetching, type \".vfpc load\"."), true);
		});

		LOG_ERROR("API Call To {}: JSON parse error: {} (Offset: {})",
			url, rapidjson::GetParseError_En(out.GetParseError()), out.GetErrorOffset());

		LOG_DEBUG("API Call To {}: Body prefix: {}", url, buf.substr(0, 200));

		// Ensure 'out' is safe even after a parse failure
		out.SetArray();
		return false;
	}

	LOG_TRACE("API Call: JSON parsed successfully (root type={})", (int)out.GetType());
	return true;
}

bool CVFPCPlugin::fileCall(rapidjson::Document& out)
{
	std::stringstream ss;
	std::ifstream ifs;

	std::string path = GetPath();
	path += DATA_FILE;
	LOG_TRACE("Opening File: {}", DATA_FILE);

	ifs.open(path.c_str(), ios::binary);
	if (ifs.is_open()) {
		ss << ifs.rdbuf();
		ifs.close();
		if (out.Parse<0>(ss.str().c_str()).HasParseError()) {
			QueueWorkerNotifications_([&](auto& batch) {
				batch.Add(fmt::format("An error occurred whilst parsing data. The plugin will not automatically attempt to reload."), true);
				batch.Add(fmt::format("To restart data fetching from the API, type '{}{}'", COMMAND_PREFIX, LOAD_COMMAND), true);
				batch.Add(fmt::format("To load data from sid.json, type '{}{}'", COMMAND_PREFIX, FILE_COMMAND), true);
			});

			LOG_DEBUG("Config Parse: {} (Offset: {})\n'", rapidjson::GetParseError_En(out.GetParseError()),
				out.GetErrorOffset());

			LOG_ERROR("File Data Parse Failed - Data Found But Unreadable");

			out.Parse<0>("[]");
			return false;
		}
	}
	else {
		QueueWorkerNotifications_([&](auto& batch) {
			batch.Add(fmt::format("File {} not found. To restart data fetching from the API, type '{}{}'",
			path, COMMAND_PREFIX, LOAD_COMMAND), true);
		});

		LOG_WARN("File not found {}", DATA_FILE);

		out.Parse<0>("[]");
		return false;
	}
	return true;
}

bool CVFPCPlugin::RouteSuggestionAllowsSidRestrictions_(
	const rapidjson::Value& sid_restrictions,
	const FlightPlanRow& row,
	const std::string& alternative) const
{
	if (!sid_restrictions.IsArray() || sid_restrictions.Empty()) return true;

	// Test the suggested initial route, not the route that just failed.
	// Preserve aircraft, suffix, EOBT and level; never mutate the filed row.
	FlightPlanRow candidate = row;
	candidate.route_points.clear();
	if (!row.first_waypoint.empty()) {
		candidate.route_points.push_back(StripRouteTokenSuffixForValidation_(row.first_waypoint));
	}
	for (const auto& token : BuildValidationRoutePoints_(split(alternative, ' '))) {
		if (token != "DCT") candidate.route_points.push_back(token);
	}

	// A matching ban counts as a match in validation so it can report BAN.
	// Suggestions must explicitly exclude it rather than interpreting it as permission.
	for (const auto& restriction : sid_restrictions.GetArray()) {
		RestrictionFailureFlags fails{};
		if (RestrictionObjectMatches_(candidate, restriction, fails) && fails.banned) {
			return false;
		}
	}

	const auto result = EvaluateSidRestrictions_(candidate, sid_restrictions);
	// Keep the existing broad type-only override; route/time failures cannot use it.
	return result.passed || !result.any_applicable ||
		SidLevelFailureCanBeOverriddenByConstraint_(candidate, sid_restrictions);
}

std::vector<std::string> CVFPCPlugin::CollectRouteExamples_(
	const rapidjson::Value& constraints,
	const std::vector<size_t>& candidates,
	const FlightPlanRow& row,
	const rapidjson::Value& sid_restrictions) const
{
	std::vector<std::string> examples;
	for (size_t idx : FilterRouteSuggestionCandidates_(constraints, candidates, row.rfl)) {
		const auto& cond = constraints[static_cast<rapidjson::SizeType>(idx)];
		const auto* routes = FindArrayMember(cond, "route");
		if (!routes) continue;

		// Each array entry is an alternative sequence, not another route segment.
		for (const auto& item : routes->GetArray()) {
			if (!item.IsString()) continue;
			std::string example = item.GetString();
			// A standalone wildcard is not a useful example; embedded ones remain.
			if (example.empty() || example == WILDCARD) continue;
			if (!RouteSuggestionAllowsSidRestrictions_(sid_restrictions, row, example)) continue;
			// Deduplicate individual alternatives across all eligible constraints,
			// preserving data order so display limits and omitted counts are stable.
			if (std::find(examples.begin(), examples.end(), example) == examples.end()) {
				examples.push_back(std::move(example));
			}
		}
	}
	return examples;
}

CVFPCPlugin::RouteMismatchDetail CVFPCPlugin::CompareRouteSequence_(
	const std::vector<std::string>& filed_route,
	const std::vector<std::string>& expected_route) const
{
	RouteMismatchDetail detail{};

	if (filed_route.empty() || expected_route.empty()) {
		return detail;
	}

	std::size_t filed_pos = 0;

	while (filed_pos < filed_route.size() &&
		filed_route[filed_pos] != expected_route.front()) {
		++filed_pos;
	}

	if (filed_pos >= filed_route.size()) {
		detail.found = true;
		detail.expected = expected_route.front();
		detail.actual = filed_route.front();
		detail.matched_tokens = 0;
		return detail;
	}

	for (std::size_t expected_pos = 0;
		expected_pos < expected_route.size();
		++expected_pos, ++filed_pos) {

		if (filed_pos >= filed_route.size()) {
			detail.found = true;
			detail.previous = expected_pos > 0 ? expected_route[expected_pos - 1] : "";
			detail.expected = expected_route[expected_pos];
			detail.actual = "<end of route>";
			detail.matched_tokens = expected_pos;
			return detail;
		}

		if (filed_route[filed_pos] != expected_route[expected_pos]) {
			detail.found = true;
			detail.previous = expected_pos > 0 ? expected_route[expected_pos - 1] : "";
			detail.expected = expected_route[expected_pos];
			detail.actual = filed_route[filed_pos];
			detail.matched_tokens = expected_pos;
			return detail;
		}
	}

	return detail;
}

CVFPCPlugin::RouteMismatchDetail CVFPCPlugin::FindBestRouteMismatch_(
	const rapidjson::Value& constraints,
	const std::vector<size_t>& candidates,
	const FlightPlanRow& row,
	const rapidjson::Value& sid_restrictions,
	const std::vector<std::string>& filed_route) const
{
	RouteMismatchDetail best{};

	if (!constraints.IsArray() || constraints.Empty()) {
		return best;
	}

	// Explain a mismatch only against the same eligible set as the examples.
	for (size_t idx : FilterRouteSuggestionCandidates_(constraints, candidates, row.rfl)) {
		const auto& cond = constraints[static_cast<rapidjson::SizeType>(idx)];

		const auto* routeArr = FindArrayMember(cond, "route");
		if (!routeArr || routeArr->Empty()) {
			continue;
		}

		for (const auto& item : routeArr->GetArray()) {
			if (!item.IsString()) {
				continue;
			}

			if (std::string(item.GetString()).empty() || item.GetString() == std::string(WILDCARD)) {
				continue;
			}
			// Do not describe a prohibited alternative as an expected route.
			if (!RouteSuggestionAllowsSidRestrictions_(sid_restrictions, row, item.GetString())) {
				continue;
			}
			std::vector<std::string> expected_route =
				split(item.GetString(), ' ');

			for (auto& token : expected_route) {
				token = to_upper(token);
			}

			const RouteMismatchDetail candidate =
				CompareRouteSequence_(filed_route, expected_route);

			if (!candidate.found) {
				continue;
			}

			if (!best.found || candidate.matched_tokens > best.matched_tokens) {
				best = candidate;
			}
		}
	}

	return best;
}

std::string CVFPCPlugin::RouteMismatchText_(
	const RouteMismatchDetail& detail) const
{
	if (!detail.found || detail.expected.empty() || detail.actual.empty()) {
		return {};
	}

	if (!detail.previous.empty()) {
		return fmt::format(
			"Expected {} after {}, found {}.",
			detail.expected,
			detail.previous,
			detail.actual);
	}

	return fmt::format(
		"Expected {}, found {}.",
		detail.expected,
		detail.actual);
}

//==============================================================
// 5. Version-check worker
//==============================================================
void CVFPCPlugin::StartVersionCheckAsync()
{
	LOG_TRACE("Starting asynchronous version check...");

	// Reset state
	version_checked.store(false, std::memory_order_release);
	validVersion.store(false, std::memory_order_release);

	// Snapshot config so worker doesn’t read mutable members
	const PluginConfig plugin_config_copy = plugin_config_;

	// Start jthread; stop_token is provided automatically
	version_thread_ = std::jthread([this, plugin_config_copy](std::stop_token st) mutable
		{
			try {
				LOG_DEBUG("Version thread: entered worker");
				const bool ok = VersionCall_Worker(plugin_config_copy, st);
				LOG_DEBUG("Version thread: worker returned {}", ok);
				validVersion.store(ok, std::memory_order_release);
			}
			catch (const std::exception& ex) {
				LOG_ERROR("Version thread exception: {}", ex.what());
				validVersion.store(false, std::memory_order_release);
			}
			catch (...) {
				LOG_ERROR("Version thread unknown exception");
				validVersion.store(false, std::memory_order_release);
			}

			version_checked.store(true, std::memory_order_release);
		});
}

bool CVFPCPlugin::VersionCall_Worker(PluginConfig plugin_config, std::stop_token st)
{
	rapidjson::Document version;

	LOG_TRACE("VersionCall_Worker_: running. stop_requested={}", st.stop_requested());

	if (!APICall(plugin_config.base_url,
		plugin_config.version_endpoint,
		st, version)) return false;

	if (st.stop_requested()) return false;

	bool out = false;

	const auto* vfpcVersion = FindMemberValue(version, "vfpc_version");
	const auto* minVersionVal = FindMemberValue(version, "min_version");

	if (vfpcVersion && vfpcVersion->IsString() &&
		minVersionVal && minVersionVal->IsString()) {

		const std::string minimumVersionText = minVersionVal->GetString();
		const std::string latestVersionText = vfpcVersion->GetString();

		const auto parsedMinVersion =
			ParseVersionVector_(minimumVersionText);

		const auto parsedCurrentVersion =
			ParseVersionVector_(latestVersionText);

		if (!parsedMinVersion || !parsedCurrentVersion) {
			LOG_ERROR(
				"Version Call: Unreadable version payload. "
				"vfpc_version='{}' min_version='{}'",
				latestVersionText,
				minimumVersionText);

			QueueWorkerNotifications_([&](auto& batch) {
				batch.Add(fmt::format("Failed to parse version information from the API - "
				"the plugin has been disabled."), true);
			});

			return false;
		}

		const std::vector<int> installedVersion = {
			thisVersion ? thisVersion[0] : 0,
			thisVersion ? thisVersion[1] : 0,
			thisVersion ? thisVersion[2] : 0
		};

		const bool minchange =
			NormaliseVersionVector_(minVersion) != NormaliseVersionVector_(*parsedMinVersion);

		const bool curchange =
			NormaliseVersionVector_(curVersion) != NormaliseVersionVector_(*parsedCurrentVersion);

		minVersion = *parsedMinVersion;
		curVersion = *parsedCurrentVersion;

		// Record all three values even when no notification is required.
		LOG_INFO(
			"Version Check: installed='{}' minimum_supported='v{}' latest='v{}'",
			VFPC_DISPLAY_VERSION,
			minimumVersionText,
			latestVersionText);

		if (CompareVersionVectors_(minVersion, installedVersion) > 0) {
			LOG_ERROR(
				"Version Call: installed version '{}' is below minimum "
				"supported version 'v{}'. Latest available version is 'v{}'.",
				VFPC_DISPLAY_VERSION,
				minimumVersionText,
				latestVersionText);

			if (minchange) {
				QueueWorkerNotifications_([&](auto& batch) {
					batch.Add(fmt::format("VFPC {} is no longer supported. "
					"Minimum supported: v{}. Latest available: v{}.",
					VFPC_DISPLAY_VERSION,
					minimumVersionText,
					latestVersionText), true);
					batch.Add(fmt::format("VFPC has been disabled. Please update the VFPC DLL."), true);
				});
			}
		}
		else if (CompareVersionVectors_(
			curVersion,
			installedVersion) > 0) {

			LOG_INFO(
				"Version Call: update available. "
				"Installed='{}' latest='v{}'.",
				VFPC_DISPLAY_VERSION,
				latestVersionText);

			if (curchange) {
				QueueWorkerNotifications_([&](auto& batch) {
					batch.Add(fmt::format("VFPC update available: installed {}; latest v{}.",
					VFPC_DISPLAY_VERSION,
					latestVersionText), true);
					batch.Add(fmt::format("You may continue using this version, "
					"but please update when convenient."), false);
				});
			}

			out = true;
		}
		else {
			LOG_DEBUG(
				"Version Call: installed version '{}' is current. "
				"Latest available version is 'v{}'.",
				VFPC_DISPLAY_VERSION,
				latestVersionText);

			out = true;
		}
	}
	else {
		LOG_ERROR("Version Call: Plugin Version Data Not Found");
		QueueWorkerNotifications_([&](auto& batch) {
			batch.Add(fmt::format("Failed to check for updates - the plugin has been disabled."), true);
		});
	}

	const auto* airacCycle = FindMemberValue(version, "cycle");
	const auto* airacDate = FindMemberValue(version, "date");

	if (airacCycle && airacCycle->IsString() &&
		airacDate && airacDate->IsString()) {

		std::string currentAirac = airacCycle->GetString();
		std::string currentAiracDate = airacDate->GetString();
		LOG_INFO("Version Call: Current AIRAC Cycle {} Date {}",
			currentAirac, currentAiracDate);
	}
	else {
		LOG_ERROR("Version Call: AIRAC Cycle/Date Data Not Found");
		QueueWorkerNotifications_([&](auto& batch) {
			batch.Add(fmt::format("Failed to read AIRAC cycle/date - the plugin has been disabled."), true);
		});
	}

	bool updatefail = false;
	vector<int> newdate = { 0, 0, 0 };
	const auto* dateVal = FindMemberValue(version, "date");
	const auto* lastUpdatedDate = FindMemberValue(version, "last_updated_date");
	const auto* lastUpdatedTime = FindMemberValue(version, "last_updated_time");

	if (dateVal && dateVal->IsString() &&
		lastUpdatedDate && lastUpdatedDate->IsString() &&
		lastUpdatedTime && lastUpdatedTime->IsString()) {

		string lastdate = version["last_updated_date"].GetString();
		if (lastdate.size() == 10) {
			try {
				int lastday = stoi(lastdate.substr(0, 2));
				int lastmonth = stoi(lastdate.substr(3, 2));
				int lastyear = stoi(lastdate.substr(6, 4));
				lastupdate[0] = lastyear;
				lastupdate[1] = lastmonth;
				lastupdate[2] = lastday;
			}
			catch (...) {
				LOG_ERROR("Version Call: Last Updated Date Data Unreadable - String->Int Failed");
				updatefail = true;
			}
		}
		else {
			LOG_ERROR("Version Call: Last Updated Date Data Unreadable - Wrong Size");
			updatefail = true;
		}
		string lasttime = version["last_updated_time"].GetString();
		if (lasttime.size() == 8) {
			try {
				int lasthour = stoi(lasttime.substr(0, 2));
				int lastmins = stoi(lasttime.substr(3, 2));
				lastupdate[3] = lasthour;
				lastupdate[4] = lastmins;
			}
			catch (...) {
				LOG_ERROR("Version Call: Last Updated Time Data Unreadable - String->Int Failed");
				updatefail = true;
			}
		}
		else {
			LOG_ERROR("Version Call: Last Updated Time Data Unreadable - Wrong Size");
			updatefail = true;
		}

		string date = version["date"].GetString();
		if (date.size() == 10) {
			try {
				int day = stoi(date.substr(0, 2));
				int month = stoi(date.substr(3, 2));
				int year = stoi(date.substr(6, 4));
				newdate[0] = year;
				newdate[1] = month;
				newdate[2] = day;
			}
			catch (...) {
				LOG_ERROR("Version Call: Date Data Unreadable - String->Int Failed");
				updatefail = true;
			}
		}
		else {
			LOG_ERROR("Version Call: Date Data Unreadable - Wrong Size");
			updatefail = true;
		}
	}
	else {
		LOG_ERROR("Version Call: Update Data Not Found");
		updatefail = true;
	}
	if (updatefail) {
		QueueWorkerNotifications_([&](auto& batch) {
			batch.Add(fmt::format("Failed to read date/last update record from API."), true);
		});
		apiUpdated = true;
	}
	else {
		bool stop = false;
		for (size_t i = 0; i < lastupdate.size(); i++) {
			if (!stop) {
				if (lastupdate[i] > timedata[i]) {
					apiUpdated = true;
					stop = true;
					LOG_DEBUG("Version Call: Update Has Occurred - Pull From API Next Pass.");
				}
				else if (lastupdate[i] != timedata[i]) {
					stop = true;
					LOG_DEBUG("Version Call: Update Has Not Occurred.");
				}
			}
		}
		if (!stop) {
			apiUpdated = true;
		}
	}
	for (size_t i = 0; i < newdate.size(); i++) {
		timedata[i] = newdate[i];
	}

	bool timefail = false;
	if (version.HasMember("time") && version["time"].IsString() &&
		version.HasMember("day") && version["day"].IsInt()) {

		int day = version["day"].GetInt();
		day += 6;
		day %= 7;
		string time = version["time"].GetString();
		if (time.size() == 8) {
			try {
				int hour = stoi(time.substr(0, 2));
				int mins = stoi(time.substr(3, 2));
				timedata[3] = hour;
				timedata[4] = mins;
				timedata[5] = day;
			}
			catch (...) {
				LOG_ERROR("Version Call: Time Data Unreadable - String->Int Failed");
				timefail = true;
			}
		}
		else {
			LOG_ERROR("Version Call: Time Data Unreadable - Wrong Size");
			timefail = true;
		}
	}
	else {
		LOG_ERROR("Version Call: Time Data Not Found");
		timefail = true;
	}

	if (timefail) {
		QueueWorkerNotifications_([&](auto& batch) {
			batch.Add(fmt::format("Failed to read day/time from API."), true);
		});
	}
	return out;
}

std::string CVFPCPlugin::RouteOutputShort_(const rapidjson::Value& constraints,
	const std::vector<size_t>& candidates,
	const FlightPlanRow& row,
	const rapidjson::Value& sid_restrictions,
	std::size_t max_examples) const
{
	const auto examples = CollectRouteExamples_(constraints, candidates, row, sid_restrictions);

	if (examples.empty()) {
		return "No permitted route match.";
	}

	std::string out = "No permitted route match. Examples: ";

	const std::size_t shown = std::min(max_examples, examples.size());
	for (std::size_t i = 0; i < shown; ++i) {
		if (i > 0) {
			out += " / ";
		}
		out += examples[i];
	}

	if (examples.size() > shown) {
		out += ". +" + std::to_string(examples.size() - shown) + " more.";
	}
	else {
		out += ".";
	}

	return TruncateForDisplay_(out, 160);
}

std::string CVFPCPlugin::RouteOutputFailureDetail_(const rapidjson::Value& constraints,
	const std::vector<size_t>& candidates,
	const FlightPlanRow& row,
	const rapidjson::Value& sid_restrictions,
	std::size_t max_examples) const
{
	const auto examples = CollectRouteExamples_(constraints, candidates, row, sid_restrictions);

	if (examples.empty()) {
		return "Valid Initial Routes: None.";
	}

	std::string out = "Valid Initial Routes: ";

	const std::size_t shown = std::min(max_examples, examples.size());
	for (std::size_t i = 0; i < shown; ++i) {
		if (i > 0) {
			out += " / ";
		}
		out += examples[i];
	}

	if (examples.size() > shown) {
		out += " / ... +" + std::to_string(examples.size() - shown) + " more";
	}

	return out;
}

//==============================================================
// 6. Airport snapshot loading / worker helpers
//==============================================================
void CVFPCPlugin::getSids()
{
	airport_generation_.fetch_add(1, std::memory_order_acq_rel);
	if (airport_thread_.joinable()) airport_thread_.request_stop();
	PublishAirportSnapshot_(nullptr, "reload requested");
	airport_reload_requested_.store(true, std::memory_order_release);
	RevalidateTrackedFlightPlans_("airport reload requested");
}

bool CVFPCPlugin::FetchSidsInto_(SidSource source,
	const std::string& activeAirportIcao,
	std::stop_token st,
	rapidjson::Document& out)
{
	out.SetObject();

	if (activeAirportIcao.empty()) {
		LOG_WARN("FetchSidsInto_: Active airport ICAO is empty");
		return false;
	}

	if (source == SidSource::File) {
		LOG_TRACE("FetchSidsInto_: File Mode requested airport = '{}'", activeAirportIcao);

		rapidjson::Document full_file_data;
		if (!fileCall(full_file_data)) {

			LOG_ERROR("FetchSidsInto_: fileCall failed");
			out.SetObject();
			return false;
		}

		if (!ExtractSingleAirportToObject_(full_file_data, activeAirportIcao, out)) {

			QueueWorkerNotifications_([&](auto& batch) {
				batch.Add(fmt::format("Airport '{}' was not found in {}. Use '{}{}' to return to API loading.",
				activeAirportIcao,
				DATA_FILE,
				COMMAND_PREFIX,
				LOAD_COMMAND), true);
			});

			LOG_ERROR("FetchSidsInto_: ExtractSingleAirportToObject_ failed for {}", activeAirportIcao);

			out.SetObject();
			return false;
		}

		LOG_INFO("FetchSidsInto_: file data filtered to airport '{}'.", activeAirportIcao);
		return out.IsObject();
	}

	std::string endpoint = plugin_config_.airport_endpoint + activeAirportIcao;
	LOG_DEBUG("FetchSidsInto_: API mode requested airport='{}' endpoint='{}'",
		activeAirportIcao, endpoint);
	rapidjson::Document api_data;
	if (!APICall(plugin_config_.base_url, endpoint, st, api_data)) {

		LOG_ERROR("FetchSidsInto_: APICall failed for {}", activeAirportIcao);
		out.SetObject();
		return false;
	}

	if (!ExtractSingleAirportToObject_(api_data, activeAirportIcao, out)) {

		LOG_WARN("FetchSidsInto_: airport '{}' was not found in {}", activeAirportIcao, DATA_FILE);
		out.SetObject();
		return false;
	}


	return out.IsObject();
}

bool CVFPCPlugin::ExtractSingleAirportToObject_(const rapidjson::Document& in,
	const std::string& airport_icao,
	rapidjson::Document& out) const
{
	out.SetObject();

	LOG_TRACE("ExtractSingleAirportToObject_: requested airport='{}' root type = {}",
		airport_icao,
		static_cast<int>(in.GetType()));

	if (airport_icao.empty()) {
		LOG_ERROR("ExtractSingleAirportToObject_: airport ICAO is empty");
		return false;
	}

	auto& alloc = out.GetAllocator();
	if (in.IsObject()) {

		const auto* airports = FindArrayMember(in, "airports");
		if (airports) {
			for (rapidjson::SizeType i = 0; i < airports->Size(); ++i) {
				const auto& airport = (*airports)[i];

				if (!airport.IsObject()) {
					continue;
				}

				const auto* icao = FindMemberValue(airport, "icao");
				if (!icao || !icao->IsString()) {
					continue;
				}

				if (airport_icao == icao->GetString()) {
					out.CopyFrom(airport, alloc);
					return true;
				}
			}

			LOG_ERROR("ExtractSingleAirportToObject_: airport '{}' not found in airports array",
				airport_icao);
			return false;
		}
		
		const auto* icao = FindMemberValue(in, "icao");
		if (!icao || !icao->IsString()) {

			LOG_ERROR("ExtractSingleAirportToObject_: single-airport JSON has no valid 'icao'");
			return false;
		}

		if (airport_icao != icao->GetString()) {

			LOG_ERROR("ExtractSingleAirportToObject_: requested airport '{}' does not match airport '{}'",
				airport_icao, icao->GetString());
			return false;
		}

		out.CopyFrom(in, alloc);
		return true;
	}

	if (in.IsArray()) {
		for (rapidjson::SizeType i = 0; i < in.Size(); ++i) {
			const auto& airport = in[i];
			if (!airport.IsObject()) {
				continue;
			}
			const auto* icao = FindMemberValue(airport, "icao");
			if (!icao || !icao->IsString()) {
				continue;
			}
			if (airport_icao == icao->GetString()) {
				out.CopyFrom(airport, alloc);
				return true;
			}
		}
		LOG_ERROR("ExtractSingleAirportToObject_: airport '{}' not found in array", airport_icao);
		return false;
	}

	LOG_ERROR("ExtractSingleAirportToObject_: root JSON is neither object nor array(type = {})",
		static_cast<int>(in.GetType()));

	return false;
}

//==============================================================
// 7. Validation helper passes
//==============================================================
std::vector<bool> CVFPCPlugin::checkDestination(const rapidjson::Value& conditions,
	const std::string& destination,
	std::vector<bool>& in) const
{
	std::vector<bool> out (conditions.Size(), false);
	bool explicit_destination_match = false;

	// Search only constraints currently in consideration.
	for (size_t i = 0; i < conditions.Size(); i++) {
		if (i >= in.size() || !in[i]) continue;
		const auto& cond = conditions[i];
		if (!ConstraintAllowsDestination_(cond, destination)) continue;

		const auto* dests = FindArrayMember(cond, "dests");
		if (dests && !dests->Empty() && !destArrayContains(*dests, destination).empty()) {
			explicit_destination_match = true;
			break;
		}
	}

	for (size_t i = 0; i < conditions.Size(); i++) {
		if (i >= in.size() || !in[i]) continue;
		const auto& cond = conditions[i];
		if (!ConstraintAllowsDestination_(cond, destination)) continue;

		if (explicit_destination_match) {
			const auto* dests = FindArrayMember(cond, "dests");
			out[i] = dests && !dests->Empty() && !destArrayContains(*dests, destination).empty();
		}
		else {
			out[i] = true;
		}
	}
	return out;
}

std::vector<bool> CVFPCPlugin::checkExitPoint(const rapidjson::Value& conditions,
	const std::vector<std::string>& points,
	std::vector<bool>& in) const
{
	std::vector<bool> out{};
	out.reserve(conditions.Size());

	for (rapidjson::SizeType i = 0; i < conditions.Size(); i++) {
		if (!in[i]) {
			out.push_back(false);
			continue;
		}

		bool res = true;

		const auto& cond = conditions[i];
		const auto* pointsArr = FindArrayMember(cond, "points");
		if (pointsArr && !pointsArr->Empty()) {
			bool temp = false;
			for (const std::string& each : points) {
				if (arrayContainsString(*pointsArr, each)) {
					temp = true;
					break;
				}
			}
			if (!temp) {
				res = false;
			}
		}
		const auto* nopointsArr = FindArrayMember(cond, "nopoints");
		if (nopointsArr && !nopointsArr->Empty()) {
			bool temp = false;
			for (const std::string& each : points) {
				if (arrayContainsString(*nopointsArr, each)) {
					temp = true;
					break;
				}
			}
			if (temp) {
				res = false;
			}
		}
		out.push_back(res);
	}
	return out;
}

std::vector<bool> CVFPCPlugin::checkRoute(
	const rapidjson::Value& sid_constraints,
	const std::vector<std::string>& filed_route,
	std::vector<bool>& in,
	std::vector<std::string>* route_advisories) const
{
	std::vector<bool> out{};
	out.reserve(sid_constraints.Size());

	std::vector<std::string> advisory_candidates;
	bool has_clean_success = false;

	for (size_t i = 0; i < sid_constraints.Size(); i++) {
		if (!in[i]) {
			out.push_back(false);
			continue;
		}

		bool result = true;
		std::vector<std::string> local_advisories;

		const auto& constraint = sid_constraints[i];
		if (!constraint.IsObject()) {
			out.push_back(false);
			continue;
		}

		const auto* route_array = FindArrayMember(constraint, "route");
		if (route_array && !route_array->Empty()) {
			if (!routeContains(filed_route, *route_array, &local_advisories)) {
				result = false;
			}
		}

		const auto* noroute_array = FindArrayMember(constraint, "noroute");
		if (noroute_array && !noroute_array->Empty()) {
			std::vector<std::string> noroute_advisories;

			if (routeContains(filed_route, *noroute_array, &noroute_advisories)) {
				result = false;
			}
		}

		if (result) {
			if (local_advisories.empty()) {
				has_clean_success = true;
			}
			else {
				advisory_candidates.insert(
					advisory_candidates.end(),
					local_advisories.begin(),
					local_advisories.end());
			}
		}

		out.push_back(result);
		LOG_TRACE("Route Check: Completed with {} result", BoolToString(result));
	}

	if (route_advisories && !has_clean_success) {
		std::sort(advisory_candidates.begin(), advisory_candidates.end());
		advisory_candidates.erase(
			std::unique(advisory_candidates.begin(), advisory_candidates.end()),
			advisory_candidates.end());

		for (const auto& advisory : advisory_candidates) {
			if (std::find(route_advisories->begin(),
				route_advisories->end(),
				advisory) == route_advisories->end())
			{
				route_advisories->push_back(advisory);
			}
		}
	}

	return out;
}

std::vector<bool> CVFPCPlugin::checkMinMax(const rapidjson::Value& conditions,
	int RFL,
	std::vector<bool>& in) const
{
	std::vector<bool> out{};
	for (size_t i = 0; i < conditions.Size(); i++) {
		if (!in[i]) {
			out.push_back(false);
			continue;
		}

		bool res = true;

		int Min, Max;

		const auto& condition = conditions[i];
		if (!condition.IsObject()) {
			out.push_back(false);
			continue;
		}

		const auto* minObj = FindMemberValue(condition, "min");
		if (minObj && minObj->IsInt()) {
			if ((Min = minObj->GetInt()) > 0 && (RFL / 100) < Min) {
				res = false;

			}
		}

		//Max Level
		const auto* maxObj = FindMemberValue(condition, "max");
		if (maxObj && maxObj->IsInt()) {
			if ((Max = maxObj->GetInt()) > 0 && (RFL / 100) > Max) {
				res = false;
			}
		}
		out.push_back(res);
	}
	return out;
}

std::vector<bool> CVFPCPlugin::checkDirection(const rapidjson::Value& conditions,
	int RFL,
	vector<bool>& in)const
{
	vector<bool> out{};
	out.reserve(conditions.Size());

	for (size_t i = 0; i < conditions.Size(); i++) {
		if (!in[i]) {
			out.push_back(false);
			continue;
		}

		//Assume any level valid if no "EVEN" or "ODD" declaration
		bool res = true;

		const auto& condition = conditions[i];
		const auto* dirObj = FindMemberValue(condition, "dir");
		if (!dirObj || !dirObj->IsString()) {
			out.push_back(res);
			continue;
		}

		string direction = dirObj->GetString();
		direction = to_upper(direction);
		LOG_TRACE("Direction Check: RFL={} dir='{}'", RFL, direction);
		if (direction == EVEN_DIRECTION) {
			//Assume invalid until condition matched
			res = false;
			//Non-RVSM (Above FL410)
			if ((RFL > RVSM_UPPER && ((RFL - RVSM_UPPER) / 1000) % 4
				== 2)) {

				res = true;
			}
			//RVSM (FL290-410) or Below FL290
			else if (RFL <= RVSM_UPPER && (RFL / 1000) % 2 == 0) {
				res = true;
			}
		}
		else if (direction == ODD_DIRECTION) {
			//Assume invalid until condition matched
			res = false;
			//Non-RVSM (Above FL410)
			if ((RFL > RVSM_UPPER && ((RFL - RVSM_UPPER) / 1000) % 4
				== 0)) {
				res = true;
			}
			//RVSM (FL290-410) or Below FL290
			else if (RFL <= RVSM_UPPER && (RFL / 1000) % 2 == 1) {
				res = true;
			}
		}
		LOG_TRACE("Direction Check: Completed with {} result", res ? "PASSED" : "FAILED");
		out.push_back(res);
	}
	return out;
}

namespace
{
	bool AlertWarningApplies_(const rapidjson::Value& condition,
		const rapidjson::Value& alert,
		int rfl)
	{
		if (!alert.IsObject()) {
			return false;
		}

		const auto* alertMin = FindMemberValue(alert, "min");
		const auto* alertMax = FindMemberValue(alert, "max");

		const auto* conditionMin = FindMemberValue(condition, "min");
		const auto* conditionMax = FindMemberValue(condition, "max");

		const auto* minVal =
			(alertMin && alertMin->IsInt()) ? alertMin :
			(conditionMin && conditionMin->IsInt()) ? conditionMin :
			nullptr;

		const auto* maxVal =
			(alertMax && alertMax->IsInt()) ? alertMax :
			(conditionMax && conditionMax->IsInt()) ? conditionMax :
			nullptr;

		// No level condition means this is a general warning.
		if (!minVal && !maxVal) {
			return true;
		}

		const int rfl_fl = rfl / 100;

		if (minVal && minVal->GetInt() > 0 && rfl_fl < minVal->GetInt()) {
			return true;
		}

		if (maxVal && maxVal->GetInt() > 0 && rfl_fl > maxVal->GetInt()) {
			return true;
		}

		return false;
	}
}

std::vector<bool> CVFPCPlugin::checkAlerts(const rapidjson::Value& constraint,
	bool* warn,
	vector<bool>& in,
	int rfl) const
{
	vector<bool> out{};
	out.reserve(constraint.Size());

	for (rapidjson::SizeType i = 0; i < constraint.Size(); ++i) {
		// If a constraint for this index is already false, 
		// skip processing and keep it false in output.
		if (!in[i]) {
			out.push_back(false);
			continue;
		}

		const auto& condition = constraint[i];
		if (!condition.IsObject()) {
			out.push_back(false);
			continue;
		}

		bool res = true;

		const auto* alerts = FindArrayMember(condition, "alerts");
		if (!alerts || alerts->Empty()) {
			out.push_back(res);
			continue;
		}

		for (rapidjson::SizeType j = 0; j < alerts->Size(); ++j) {
			const auto& alert = (*alerts)[j];
			if (!alert.IsObject()) {
				continue;
			}

			if (const auto* ban = FindMemberValue(alert, "ban");
				ban && ban->IsBool() && ban->GetBool()) {
				res = false;
			}

			if (const auto* warnValue = FindMemberValue(alert, "warn");
				warnValue && warnValue->IsBool() && warnValue->GetBool()) {

				const bool applies = AlertWarningApplies_(condition, alert, rfl);

				LOG_TRACE("Alert warning check: rfl_fl={} applies={}",
					rfl / 100,
					applies);

				if (applies) {
					*warn = true;
				}
			}
		}

		out.push_back(res);
	}

	return out;
}

bool CVFPCPlugin::RestrictionTypeSelectorMatches_(
	const rapidjson::Value& typesArr,
	const FlightPlanRow& row) const
{
	if (!typesArr.IsArray() || typesArr.Empty()) {
		return true;
	}

	if (arrayContainsString(typesArr, row.aircraft_type)) {
		return true;
	}

	if (arrayContainsString(typesArr, row.engine_type)) {
		return true;
	}

	return false;
}

bool CVFPCPlugin::RestrictionSelectorsMatch_(const FlightPlanRow& row,
	const rapidjson::Value& restriction) const
{
	if (!restriction.IsObject()) {
		return false;
	}

	// ----------------------------------------------------------
	// suffix
	// ----------------------------------------------------------
	if (const auto* suffixArr = FindArrayMember(restriction, "suffix")) {
		if (!suffixArr->Empty()) {
			if (!arrayContainsEnding(*suffixArr, row.sid_suffix)) {
				return false;
			}
		}
	}

	// ----------------------------------------------------------
	// aircraft / engine types
	// ----------------------------------------------------------
	if (const auto* typesArr = FindArrayMember(restriction, "types")) {

		const bool type_match =
			RestrictionTypeSelectorMatches_(*typesArr, row);

		LOG_TRACE(
			"RestrictionTypesMatch_: callsign='{}' aircraft_type='{}' engine_type='{}' result={}",
			row.callsign,
			row.aircraft_type,
			row.engine_type,
			type_match);

		if (!type_match) {
			return false;
		}
	}

	// ----------------------------------------------------------
	// Route selector (SID-level applicability by initial airway)
	// ----------------------------------------------------------
	LOG_TRACE("RestrictionSelectorsMatch_: callsign='{}' has_route={} type='{}' ac_type='{}' engine_type='{}'",
		row.callsign,
		FindMemberValue(restriction, "route") != nullptr,
		restriction.HasMember("route") ? "member" : "no-member",
		row.aircraft_type,
		row.engine_type);

	if (const auto* routeArr = FindArrayMember(restriction, "route")) {
		const std::string route_text = fmt::format("{}", fmt::join(row.route_points, " "));

		LOG_TRACE("RestrictionSelectorsMatch_: route selector present size={} first_waypoint='{}' route='{}'",
			routeArr->Size(),
			row.first_waypoint,
			route_text);

		if (!routeArr->Empty()) {
			const auto cleaned_route = BuildValidationRoutePoints_(row.route_points);

			if (!SidLevelRestrictionRouteMatches_(
				*routeArr,
				cleaned_route,
				row.first_waypoint)) {
				return false;
			}
		}
	}

	return true;
}

bool CVFPCPlugin::RestrictionObjectMatches_(const FlightPlanRow& row,
	const rapidjson::Value& restriction,
	RestrictionFailureFlags& fails) const
{
	if (!restriction.IsObject()) {
		return false;
	}

	RestrictionFailureFlags local{};

// ----------------------------------------------------------
// suffix / route applicability first
// ----------------------------------------------------------

	// Suffix mismatch means this restriction does not apply.
	if (const auto* suffixArr = FindArrayMember(restriction, "suffix")) {
		if (!suffixArr->Empty()) {
			if (!arrayContainsEnding(*suffixArr, row.sid_suffix)) {
				return false;
			}
		}
	}

	// Route mismatch means this restriction does not apply.
	if (const auto* routeArr = FindArrayMember(restriction, "route")) {
		if (!routeArr->Empty()) {
			const auto cleaned_route = BuildValidationRoutePoints_(row.route_points);

			if (!SidLevelRestrictionRouteMatches_(
				*routeArr,
				cleaned_route,
				row.first_waypoint)) {
				return false;
			}
		}
	}

	// ----------------------------------------------------------
	// aircraft / engine type eligibility
	// ----------------------------------------------------------

	// Type mismatch means the restriction applies, but the aircraft is not eligible.
	if (const auto* typesArr = FindArrayMember(restriction, "types")) {
		if (!typesArr->Empty()) {
			const bool type_match =
				RestrictionTypeSelectorMatches_(*typesArr, row);

			LOG_TRACE(
				"RestrictionObjectMatches_: callsign='{}' aircraft_type='{}' engine_type='{}' type_match={}",
				row.callsign,
				row.aircraft_type,
				row.engine_type,
				type_match);

			if (!type_match) {
				fails.type = true;
				return false;
			}
		}
	}

	// ----------------------------------------------------------
	// time window: applicable restriction must pass time
	// ----------------------------------------------------------
	const auto* startObj = FindMemberValue(restriction, "start");
	const auto* endObj = FindMemberValue(restriction, "end");

	if (startObj && endObj && startObj->IsObject() && endObj->IsObject()) {
		if (!checkTimeWindow(row.eobt, restriction)) {
			local.time = true;

			fails.time = true;
			return false;
		}
	}

	// ----------------------------------------------------------
	// banned
	// ----------------------------------------------------------
	// A matching banned restriction is still a MATCH.
	// Do not return false here, otherwise the constraint is removed
	// before route matching and the result becomes RTE instead of BAN.

	if (const auto* bannedValue = FindMemberValue(restriction, "banned");
		bannedValue && bannedValue->IsBool() && bannedValue->GetBool()) {
		fails.banned = true;
		return true;
	}

	return true;
}

CVFPCPlugin::SidRestrictionResult
CVFPCPlugin::EvaluateSidRestrictions_(const FlightPlanRow& row,
	const rapidjson::Value& sid_restrictions) const
{
	SidRestrictionResult result{};

	if (!sid_restrictions.IsArray() || sid_restrictions.Empty()) {
		result.has_restrictions = false;
		result.any_applicable = false;
		result.passed = true;
		return result;
	}

	result.has_restrictions = true;
	result.any_applicable = false;
	result.passed = false;

	for (rapidjson::SizeType i = 0; i < sid_restrictions.Size(); ++i) {
		const auto& restriction = sid_restrictions[i];
		if (!restriction.IsObject()) {
			continue;
		}

		RestrictionFailureFlags local_fails{};

		if (RestrictionObjectMatches_(row, restriction, local_fails)) {
			result.any_applicable = true;
			result.passed = true;
			return result;
		}

		const bool applicable_but_failed =
			local_fails.suffix ||
			local_fails.type ||
			local_fails.time ||
			local_fails.banned;

		if (applicable_but_failed) {
			result.any_applicable = true;

			result.fails.suffix = result.fails.suffix || local_fails.suffix;
			result.fails.type = result.fails.type || local_fails.type;
			result.fails.time = result.fails.time || local_fails.time;
			result.fails.banned = result.fails.banned || local_fails.banned;
		}
	}

	return result;
}

bool CVFPCPlugin::SidLevelFailureCanBeOverriddenByConstraint_(
	const FlightPlanRow& row,
	const rapidjson::Value& sid_restrictions) const
{
	if (!sid_restrictions.IsArray() || sid_restrictions.Empty()) {
		return false;
	}

	bool has_broad_type_only_failure = false;

	for (const auto& restriction : sid_restrictions.GetArray()) {
		if (!restriction.IsObject()) {
			continue;
		}

		RestrictionFailureFlags fails{};

		if (RestrictionObjectMatches_(row, restriction, fails)) {
			continue;
		}

		const bool applicable_but_failed =
			fails.suffix ||
			fails.type ||
			fails.time ||
			fails.banned;

		if (!applicable_but_failed) {
			continue;
		}

		const bool has_suffix_selector =
			FindMemberValue(restriction, "suffix") != nullptr;

		const bool has_route_selector =
			FindMemberValue(restriction, "route") != nullptr;

		const bool has_time_selector =
			FindMemberValue(restriction, "start") != nullptr ||
			FindMemberValue(restriction, "end") != nullptr;

		// If the failed restriction is suffix-specific, route-specific,
		// time-specific, or banned, it is a hard SID-level failure.
		if (has_suffix_selector ||
			has_route_selector ||
			has_time_selector ||
			fails.time ||
			fails.banned)
		{
			return false;
		}

		// Only broad type-only failures may be overridden.
		if (fails.type && FindArrayMember(restriction, "types")) {
			has_broad_type_only_failure = true;
		}
	}

	return has_broad_type_only_failure;
}

CVFPCPlugin::ConstraintRestrictionResult
CVFPCPlugin::EvaluateConstraintRestrictions_(const FlightPlanRow& row,
	const rapidjson::Value& restriction_array) const
{
	ConstraintRestrictionResult result{};

	if (!restriction_array.IsArray() || restriction_array.Empty()) {
		result.has_restrictions = false;
		result.passed = true;
		return result;
	}

	result.has_restrictions = true;
	result.passed = false;

	for (rapidjson::SizeType i = 0; i < restriction_array.Size(); ++i) {
		const auto& restriction = restriction_array[i];
		RestrictionFailureFlags local_fails{};
		if (RestrictionObjectMatches_(row, restriction, local_fails))
		{
			result.passed = true;
			result.fails.banned = result.fails.banned || local_fails.banned;
			return result;
		}
		result.fails.suffix = result.fails.suffix || local_fails.suffix;
		result.fails.type = result.fails.type || local_fails.type;
		result.fails.time = result.fails.time || local_fails.time;
		result.fails.banned = result.fails.banned || local_fails.banned;
	}
	return result;
}

std::vector<bool> CVFPCPlugin::CheckConstraintRestrictions_(const FlightPlanRow& row,
	const rapidjson::Value& conditions,
	RestrictionFailureFlags& aggregate_failures,
	std::vector<bool>& in) const
{
	std::vector<bool> out{};
	out.reserve(conditions.Size());

	for (rapidjson::SizeType i = 0; i < conditions.Size(); ++i) {
		if (!in[i]) {
			out.push_back(false);
			continue;
		}

		const auto& condition = conditions[i];
		if (!condition.IsObject()) {
			out.push_back(false);
			continue;
		}

		const auto* restrictionArr = FindArrayMember(condition, "restrictions");
		if (!restrictionArr) {
			out.push_back(true); // no constraint-level narrowing
			continue;
		}

		const auto restriction_result = EvaluateConstraintRestrictions_(row, *restrictionArr);

		if (!restriction_result.passed) {
			aggregate_failures.suffix = aggregate_failures.suffix || restriction_result.fails.suffix;
			aggregate_failures.type = aggregate_failures.type || restriction_result.fails.type;
			aggregate_failures.time = aggregate_failures.time || restriction_result.fails.time;
			aggregate_failures.banned = aggregate_failures.banned || restriction_result.fails.banned;
		}

		out.push_back(restriction_result.passed);
	}
	return out;
}

bool CVFPCPlugin::RouteWouldMatchConstraintRejectedByTime_(
	const FlightPlanRow& row,
	const rapidjson::Value& constraints,
	const std::vector<size_t>& candidates_before_restrictions,
	const std::vector<std::string>& normalised_route) const
{
	for (size_t idx : candidates_before_restrictions) {
		if (idx >= constraints.Size()) {
			continue;
		}

		const auto& constraint =
			constraints[static_cast<rapidjson::SizeType>(idx)];

		if (!constraint.IsObject()) {
			continue;
		}

		const auto* restrictionArr = FindArrayMember(constraint, "restrictions");
		if (!restrictionArr || restrictionArr->Empty()) {
			continue;
		}

		const auto restriction_result =
			EvaluateConstraintRestrictions_(row, *restrictionArr);

		if (restriction_result.passed || !restriction_result.fails.time) {
			continue;
		}

		const auto* routeArr = FindArrayMember(constraint, "route");
		if (!routeArr || routeArr->Empty()) {
			continue;
		}

		if (routeContains(normalised_route, *routeArr, nullptr)) {
			return true;
		}
	}

	return false;
}

//==============================================================
// 8. Validation support helpers
//==============================================================
// 8a. Flight-plan parsing and normalisation helpers.
CVFPCPlugin::ValidationResult CVFPCPlugin::ValidateFlightPlan_(const FlightPlanRow& row) const
{
	LOG_TRACE("ValidateFlightPlan_: callsign='{}' eobt='{}' origin='{}' dest='{}' sid='{}' fwp='{}'",
		row.callsign,
		row.eobt,
		row.origin,
		row.destination,
		row.sid,
		row.first_waypoint);
	LOG_TRACE("ValidateFlightPlan_: callsign='{}' is_ifr={} sid_suffix='{}'",
		row.callsign,
		row.is_ifr,
		row.sid_suffix);
	LOG_TRACE("ValidateFlightPlan_: callsign='{}' aircraft_type='{}' engine_type='{}' pbn='{}' has_rnav1={}",
		row.callsign,
		row.aircraft_type,
		row.engine_type,
		row.pbn,
		row.has_rnav1);

	ValidationResult validationResult = initialiseResults(row.callsign);

	// -----------------------------
	// 1. IFR gating
	// -----------------------------

	if (!IsDepartureAirportSelected_(row.origin)) {
		SetNotChecked_(validationResult, "OFF");
		SetField_(validationResult, VF_ORIGIN, "Not Checked",
			"Origin is outside the selected controller scope. " + ControllerScopeDescription_());
		return validationResult;
	}

	if (!row.is_ifr) {
		SetNotChecked_(validationResult, "VFR");

		SetField_(validationResult, VF_SID, "Not Checked",
			"Flight plan type is not IFR; SID validation not applicable.");

		LOG_TRACE("ValidateFlightPlan_: callsign='{}' skipped because flight plan is not IFR",
			row.callsign);

		return validationResult;
	}

	// Read immutable validation data safely across threads.
	auto validation_data = AirportSnapshotFor_(row.origin);

	// -----------------------------
	// 2. Snapshot availability
	// -----------------------------
	if (!validation_data) {
		SetPending_(validationResult, "PDG");

		SetField_(validationResult, VF_SID, "Loading", "Airport data not loaded yet.");

		LOG_TRACE("ValidateFlightPlan_: callsign='{}' pending because airport snapshot is not loaded",
			row.callsign);

		return validationResult;
	}

	// ----------------------------------------------------------
	// 4. Departure runway availability
	// ----------------------------------------------------------
	/************************************************************
	* EuroScope can initially expose flight plans before a
	* departure runway has been selected.
	* Flightplans should not be validated during this temporary
	* state because the SID may not yet have been recognised or 
	* assigned.
	*************************************************************/
	
	if (row.departure_rwy.empty()) {
		SetPending_(validationResult, "PDG");

		SetField_(validationResult,
			VF_SID,
			"Waiting for Runway",
			"Departure runway has not yet been assigned.");

		SetBlockedFields_(validationResult,
			{
				VF_DESTINATION,
				VF_EXIT_POINT,
				VF_ROUTE,
				VF_MIN_MAX,
				VF_ODD_EVEN,
				VF_SUFFIX,
				VF_RESTRICTIONS,
				VF_WARNINGS,
				VF_BANS
			},
			"Validation deferred until a departure runway is assigned.");

		SetField_(validationResult,
			VF_SYNTAX,
			"Not Checked",
			"Route syntax validation deferred until a departure runway is assigned.");

		LOG_TRACE(
			"ValidateFlightPlan_: callsign='{}' pending because no departure runway is assigned",
			row.callsign);

		return validationResult;
	}

	if (row.engine_type == "?") {
		const auto evaluations = EvaluateUnknownEngineTypes_(row, *validation_data,
			validationResult);
		for (const auto& evaluation : evaluations) {
			LOG_DEBUG(
				"Unknown engine type evaluation: callsign='{}' assumed_type='{}' result='{}' status='{}'",
				row.callsign,
				evaluation.engine_type,
				TagMnemonicFromResult_(evaluation.result),
				evaluation.result.fields[VF_STATUS].summary);
		}
		return ConsolidateEngineTypeEvaluations_(row, evaluations);
	}

	// Reuse the same immutable airport snapshot for the validation pass.
	return ValidateFlightPlanForEngineType_(row, *validation_data,
		std::move(validationResult));
}

std::array<CVFPCPlugin::EngineTypeEvaluation, 4>
CVFPCPlugin::EvaluateUnknownEngineTypes_(
	const FlightPlanRow& row,
	const AirportValidationData& validation_data,
	const ValidationResult& initial_result) const
{
	// Known GetEngineType() values documented by the EuroScope SDK.
	constexpr std::array<char, 4> engine_types{ 'P', 'T', 'J', 'E' };
	std::array<EngineTypeEvaluation, engine_types.size()> evaluations{};
	FlightPlanRow hypothetical_row = row;

	for (size_t i = 0; i < engine_types.size(); ++i) {
		hypothetical_row.engine_type = engine_types[i];
		evaluations[i].engine_type = engine_types[i];
		evaluations[i].result = ValidateFlightPlanForEngineType_(
			hypothetical_row, validation_data, initial_result);
	}
	return evaluations;
}

CVFPCPlugin::ValidationResult CVFPCPlugin::ConsolidateEngineTypeEvaluations_(
	const FlightPlanRow& row,
	const std::array<EngineTypeEvaluation, 4>& evaluations) const
{
	const auto& first = evaluations.front().result;
	const auto all_status = [&](ValidationStatus status) {
		return std::all_of(evaluations.begin(), evaluations.end(), [status](const auto& e) {
			return e.result.status == status;
		});
	};
	const bool all_passed = all_status(ValidationStatus::Passed);
	const bool all_failed = all_status(ValidationStatus::Failed);

	const auto same_field = [&](size_t index) {
		const auto& f = first.fields[index];
		return std::all_of(evaluations.begin(), evaluations.end(), [&](const auto& e) {
			const auto& other = e.result.fields[index];
			return f.summary == other.summary && f.full == other.full &&
				f.failure == other.failure && f.prefer_summary == other.prefer_summary;
		});
	};

	// A restriction advisory can be confirmed independently of
	// engine type only when every evaluation passes and the
	// complete restriction result is identical across all four.
	//
	// Do not promote differing or engine-dependent restrictions
	// to a confirmed advisory.
	const bool common_restriction_advisory =
		all_passed &&
		same_field(VF_RESTRICTIONS) &&
		first.fields[VF_RESTRICTIONS].summary == "Restriction Advisory." &&
		!FieldIndicatesFailure_(first.fields[VF_RESTRICTIONS]);

	// Identical complete results need no special explanation or warning.
	bool identical = all_passed || all_failed;
	for (size_t i = 0; identical && i < VF_FIELD_COUNT; ++i) {
		identical = same_field(i);
	}
	if (identical) {
		auto result = first;
		result.ready = true;
		result.itemString = TagMnemonicFromResult_(result);
		return result;
	}

	auto result = initialiseResults(row.callsign);
	std::string outcomes;
	std::string conditional_advice;
	bool any_advisory = false;

	// Group identical advisory messages by applicable engine types.
	struct AdvisoryGroup {
		std::string detail;
		std::string engine_types;
	};

	std::vector<AdvisoryGroup> advisory_groups;

	for (const auto& evaluation : evaluations) {
		const auto& evaluated = evaluation.result;
		const auto mnemonic = TagMnemonicFromResult_(evaluated);

		if (!outcomes.empty()) outcomes += ", ";
		outcomes += fmt::format("{}={}", evaluation.engine_type, mnemonic);

		// Retain advisories from successful evaluations only.
		if (evaluated.status == ValidationStatus::Passed &&
			mnemonic != "OK!") {

			any_advisory = true;

			for (const auto field : { VF_WARNINGS, VF_RESTRICTIONS }) {

				// A confirmed common restriction will be reported in
				// VF_RESTRICTIONS. Do not repeat it in the grouped
				// conditional advisory messages.
				if (field == VF_RESTRICTIONS &&
					common_restriction_advisory) {
					continue;
				}

				const std::string detail = SummaryDetail_(evaluated, field);

				if (detail.empty()) continue;

				auto group = std::find_if(
					advisory_groups.begin(),
					advisory_groups.end(),
					[&](const AdvisoryGroup& entry) {
						return entry.detail == detail;
					});

				if (group == advisory_groups.end()) {
					advisory_groups.push_back({
						detail,
						std::string(1, evaluation.engine_type)
						});
				}
				else if (group->engine_types.find(evaluation.engine_type)
					== std::string::npos) {
					group->engine_types += evaluation.engine_type;
				}
			}
		}
	}

	// Format each distinct advisory once.
	for (const auto& group : advisory_groups) {
		if (group.engine_types.size() == evaluations.size()) {
			conditional_advice += " Applies to all engine types: ";
		}
		else {
			conditional_advice += " If engine type is ";

			for (size_t i = 0; i < group.engine_types.size(); ++i) {
				if (i > 0) {
					conditional_advice +=
						(i + 1 == group.engine_types.size())
						? " or " : ", ";
				}

				conditional_advice += group.engine_types[i];
			}

			conditional_advice += ": ";
		}

		conditional_advice += group.detail;
	}

	// The normal entry point handles pending/out-of-scope flights. If a
	// hypothetical pass is nevertheless pending, do not publish a verdict.
	if (std::any_of(evaluations.begin(), evaluations.end(), [](const auto& e) {
		return e.result.status == ValidationStatus::Pending;
	})) {
		SetPending_(result);
		return result;
	}

	bool common_failure = false;
	for (size_t i = VF_ORIGIN; i < VF_STATUS; ++i) {
		const auto field = static_cast<ValidationField>(i);
		if (field == VF_WARNINGS) continue;

		const bool fails_for_every_type = all_failed &&
			std::all_of(evaluations.begin(), evaluations.end(), [&](const auto& e) {
				return FieldIndicatesFailure_(e.result.fields[i]) ||
					(field == VF_SID && e.result.fields[i].summary == "SID Not Recognised");
			});
		if (fails_for_every_type) {
			common_failure = true;
			if (same_field(i)) {
				result.fields[i] = first.fields[i];
			}
			else {
				SetField_(result, field, "Failed for all engine types.",
					"This check fails for every possible engine type. Details may depend on engine type.");
				result.fields[i].failure = true;
			}
		}
		else if (field == VF_RESTRICTIONS &&
			common_restriction_advisory) {

			// Preserve the confirmed advisory as a restriction rather
			// than downgrading it to a general conditional warning.
			result.fields[i] = first.fields[i];

			result.fields[i].full =
				"Applies to all engine types: " +
				first.fields[i].full;
		}
		else if (same_field(i) && !FieldNeedsAttention_(first, field)) {
			result.fields[i] = first.fields[i];
		}
		else if (std::all_of(evaluations.begin(), evaluations.end(), [&](const auto& e) {
			return e.result.fields[i].summary == "Passed";
		})) {
			SetField_(result, field, "Passed", "Passed for all possible engine types.");
		}
		else {
			SetField_(result, field, "Not Checked",
				"No common result confirmed across all possible engine types.");
		}
	}

	if (all_passed) {
		SetPassed_(result);

		// A common restriction advisory is already represented in
		// VF_RESTRICTIONS. Create a warning only if other advice
		// remains, or the existing conditional advisory rules apply.
		if (any_advisory &&
			(!common_restriction_advisory ||
				!conditional_advice.empty())) {
			const std::string message = "Engine type unknown. All possible engine types pass; "
				"conditional advice applies (" + outcomes + ").";
			SetField_(result, VF_WARNINGS, message, message + conditional_advice);
		}
		else {
			SetField_(result, VF_WARNINGS, "No Warnings.", "No Warnings.");
		}
	}
	else if (all_failed) {
		// Preserve an independently confirmed check failure; use INV
		// if no common specific failure code can be established.
		SetFailed_(result, common_failure ? "" : "INV");

		const std::string message =
			"Engine type unknown. No possible engine type passes (" +
			outcomes + ").";

		SetField_(result, VF_WARNINGS, message, message);

		if (!common_failure || TagMnemonicFromResult_(result) == "WRN") {
			result.itemString = "INV";

			const std::string invalid_message =
				"Engine type unknown. Flight plan invalid for all possible "
				"engine types; no common specific failure code could be "
				"established (" + outcomes + ").";

			SetField_(result, VF_WARNINGS,
				invalid_message, invalid_message);
		}
	}
	else {
		// The possible engine types produce different validation outcomes.
		// The evaluation is complete, but flight plan validity cannot
		// be confirmed until the actual engine type is established.
		result.ready = true;
		result.passed = false;
		result.status = ValidationStatus::Inconclusive;
		result.itemString = "INC";
		SetField_(result, VF_STATUS, "Inconclusive", "Inconclusive");
		const std::string message = "Engine type unknown. Cannot confirm flight plan validity (" +
			outcomes + "). Confirm the actual engine type.";
		SetField_(result, VF_WARNINGS, message, message + conditional_advice);
	}

	result.itemString = TagMnemonicFromResult_(result);
	return result;
}

CVFPCPlugin::ValidationResult CVFPCPlugin::ValidateFlightPlanForEngineType_(
	const FlightPlanRow& row,
	const AirportValidationData& validation_data,
	ValidationResult validationResult) const
{
	const rapidjson::Value& airport = validation_data.airport_json;

	// ----------------------------------------------------------
	// 5. Basic field checks
	// ----------------------------------------------------------
	const bool have_origin = !row.origin.empty();
	const bool have_destination = !row.destination.empty();
	const bool have_route_text = !row.route.empty();
	const bool have_route_points = !row.route_points.empty();

	if (!have_origin) {
		SetField_(validationResult, VF_ORIGIN, "ERR", "Origin missing.");
		SetField_(validationResult, VF_SID, "ERR", "Origin missing;	SID lookup not possible.");
		SetBlockedFields_(validationResult,
			{
				VF_DESTINATION,
				VF_EXIT_POINT,
				VF_ROUTE,
				VF_MIN_MAX,

				VF_ODD_EVEN,
				VF_SUFFIX,
				VF_RESTRICTIONS,
				VF_WARNINGS,
				VF_BANS
			},
			"Blocked because origin is missing.");
	}

	if (!have_destination) {
		SetField_(validationResult, VF_DESTINATION, "ERR", "Destination missing.");
	}

	if (!have_route_text) {
		SetField_(validationResult, VF_SYNTAX, "ERR", "Route missing.");
		SetBlockedFields_(validationResult,
			{
				VF_EXIT_POINT,
				VF_ROUTE
			},
			"Blocked because route is missing.");
	}

	// ----------------------------------------------------------
	// 6. Single-airport snapshot checks
	// ----------------------------------------------------------
	bool can_use_airport_data = false;

	if (have_origin) {
		if (!airport.IsObject()) {

			SetField_(validationResult, VF_ORIGIN, "Data Error",
				"Loaded airport data is not an object.");

			SetFieldIfUnset_(validationResult, VF_SID, "ERR",
				"Loaded airport data is not a valid airport object.");

			SetBlockedFields_(validationResult,
				{
					VF_DESTINATION,
					VF_EXIT_POINT,
					VF_ROUTE,
					VF_MIN_MAX,
					VF_ODD_EVEN,
					VF_SUFFIX,
					VF_RESTRICTIONS,
					VF_WARNINGS,
					VF_BANS
				},
				"Blocked because loaded airport data is invalid.");
		}
		else {
			const auto* icao = FindMemberValue(airport, "icao");
			if (!icao || !icao->IsString()) {
				SetField_(validationResult, VF_ORIGIN, "Data Error",
					"Loaded airport data has no valid ICAO.");

				SetFieldIfUnset_(validationResult, VF_SID, "ERR",
					"Loaded airport data has no valid ICAO.");

				SetBlockedFields_(validationResult,
					{
						VF_DESTINATION,
						VF_EXIT_POINT,
						VF_ROUTE,
						VF_MIN_MAX,
						VF_ODD_EVEN,
						VF_SUFFIX,
						VF_RESTRICTIONS,
						VF_WARNINGS,
						VF_BANS
					},
					"Blocked because loaded airport data is invalid.");
			}
			else if (row.origin != icao->GetString()) {
				SetField_(validationResult, VF_ORIGIN, "Failed",
					"Flight plan origin '" + row.origin +
					"' does not match loaded airport '" + std::string(icao->GetString()) + "'.");

				SetFieldIfUnset_(validationResult, VF_SID, "ERR",
					"Flight plan origin does not match loaded airport.");

				SetBlockedFields_(validationResult,
					{
						VF_DESTINATION,
						VF_EXIT_POINT,
						VF_ROUTE,
						VF_MIN_MAX,
						VF_ODD_EVEN,
						VF_SUFFIX,
						VF_RESTRICTIONS,
						VF_WARNINGS,
						VF_BANS
					},
					"Blocked because flight plan origin does not match loaded airport.");
			}
			else {
				can_use_airport_data = true;

				LOG_TRACE("Origin airport '{}' matches the loaded airport.", row.origin);
				SetField_(validationResult, VF_ORIGIN, "Passed", "Origin matches the loaded airport.");
			}
		}
	}

	// ----------------------------------------------------------
	// 7. Syntax / normalisation checks
	// ----------------------------------------------------------
	std::vector<std::string> normalised_route =
		BuildValidationRoutePoints_(row.route_points);

	const std::string first_waypoint_for_validation =
		StripRouteTokenSuffixForValidation_(row.first_waypoint);

	std::string syntax_message;
	bool syntax_ok = false;

	if (have_route_text) {
		syntax_ok = NormaliseAndValidateRouteSyntax_(normalised_route,
			row.origin,
			row.destination,
			row.sid,
			first_waypoint_for_validation,
			syntax_message);

		if (!syntax_ok) {
			SetField_(validationResult, VF_SYNTAX, "Invalid Syntax", syntax_message);
			SetBlockedFields_(validationResult,
				{
					VF_EXIT_POINT,
					VF_ROUTE
				},
				"Blocked by route syntax error.");
		}
		else {
			LOG_TRACE("Route syntax valid for '{}'. Origin='{}' Dest = '{}' EOBT = '{}' SID = '{}' FWP = '{}' RoutePoints = {}",
				row.callsign,
				row.origin,
				row.destination,
				row.eobt,
				row.sid,
				row.first_waypoint,
				normalised_route.size());

			SetField_(validationResult, VF_SYNTAX, "Passed", "Route syntax valid.");
		}
	}

	// ----------------------------------------------------------
	// 8. SIDs defined for active airport?
	// ----------------------------------------------------------
	const rapidjson::Value* airportSids = nullptr;
	bool have_sids = false;

	if (can_use_airport_data) {

		airportSids = FindArrayMember(airport, "sids"); // Looking for { "icao": "XXXX", "sids" : [...] }
		if (!airportSids || airportSids->Empty()) {

			SetField_(validationResult, VF_SID, "No SIDs", row.origin +
				" exists in database but has no SIDs (or non - SID routes) defined.");

			SetBlockedFields_(validationResult,
				{
					VF_DESTINATION,
					VF_EXIT_POINT,
					VF_ROUTE,
					VF_MIN_MAX,
					VF_ODD_EVEN,
					VF_SUFFIX,
					VF_RESTRICTIONS,
					VF_WARNINGS,
					VF_BANS
				},
				"Blocked because no SID data is available.");
		}
		else {
			LOG_TRACE("Loaded airport has {} SID/non-SID routes defined.", airportSids->Size());
			have_sids = true;
		}
	}

	// Detect flights that appear to have filed a SID in the route,
	// but EuroScope has not recognised a SID. This sometimes happens
	// when the filed SID is not valid for the runway in use.
	if (have_sids &&
		row.sid.empty() &&
		!row.route_points.empty() &&
		LooksLikeSidDesignator_(row.route_points.front()))
	{
		const std::string first = row.route_points.front();

		SetField_(validationResult,
			VF_SID,
			"SID Not Recognised",
			"Filed route begins with '" + first +
			"' but no valid SID was recognised. "
			"Possible invalid SID for active runway.");

		SetBlockedFields_(validationResult,
			{
				VF_DESTINATION,
				VF_EXIT_POINT,
				VF_ROUTE,
				VF_MIN_MAX,
				VF_ODD_EVEN,
				VF_SUFFIX,
				VF_RESTRICTIONS,
				VF_WARNINGS,
				VF_BANS
			},
			"Blocked because the route appears to contain a SID that EuroScope did not recognise.");

		SetFailed_(validationResult, "SID");

		LOG_DEBUG(
			"ValidateFlightPlan_: callsign='{}' engine_type='{}' result='SID' status={} reason='route starts with SID point but row.sid is blank' first='{}'",
			row.callsign,
			row.engine_type,
			static_cast<int>(validationResult.status),
			first);

		return validationResult;
	}

	// ----------------------------------------------------------
	// 9. Find matching SID / non-SID route
	// ----------------------------------------------------------
	/********************************************************************************
	* This section attempts to find a matching SID or non-SID departure 
	* route in the loaded airport data, if available.
	* 
	* The logic is as follows:
	*  1. Decide whether this is a SID or non-SID departure.
	*  2. If it is a SID departure, try to match by SID/first waypoint.
	*  3. If it is non-SID, look for entry "point": "".
	*  4. Do not use row.first_waypoint.empty() alone as evidence that a SID exists.
	*********************************************************************************/
	size_t matched_sid_pos = std::string::npos;
	const rapidjson::Value* matched_sid = nullptr;
	const rapidjson::Value* constraints = nullptr;
	bool usable_sid_found = false;

	if (have_sids) {
		const bool is_non_sid_departure = row.sid.empty();

		if (is_non_sid_departure) {
			// Look for an explicit non-SID entry: { "point": "" }
			for (rapidjson::SizeType i = 0; i < airportSids->Size(); ++i) {
				const auto& sid_entry = (*airportSids)[i];
				if (!sid_entry.IsObject()) {
					continue;
				}

				const auto* pointVal = FindMemberValue(sid_entry, "point");
				if (pointVal && pointVal->IsString() &&
					std::string(pointVal->GetString()).empty()) {
					matched_sid_pos = static_cast<size_t>(i);
					break;
				}
			}
		}
		else {
			// SID departure: try to match by first waypoint / SID point.
			if (!first_waypoint_for_validation.empty()) {
				TryFindSidIndex_(*airportSids, first_waypoint_for_validation, matched_sid_pos);
			}
		}

		if (matched_sid_pos == std::string::npos) {
			if (is_non_sid_departure) {
				SetField_(validationResult, VF_SID, "SID Required",
					"Non-SID departure route not in database.");
			}
			else {
				SetField_(validationResult, VF_SID, "SID Not Found",
					row.sid + " departure not in database.");
			}

			SetBlockedFields_(validationResult,
				{
					VF_DESTINATION,
					VF_EXIT_POINT,
					VF_ROUTE,
					VF_MIN_MAX,
					VF_ODD_EVEN,
					VF_SUFFIX,
					VF_RESTRICTIONS,
					VF_WARNINGS,
					VF_BANS
				},
				"Blocked because no matching SID or non-SID route was found.");
		}
		else {
			const auto sid_index = static_cast<rapidjson::SizeType>(matched_sid_pos);
			matched_sid = &(*airportSids)[sid_index];

			if (!matched_sid->IsObject()) {
				SetField_(validationResult, VF_SID, "SID Data Invalid",
					"SID data entry is not an object.");

				SetBlockedFields_(validationResult,
					{
						VF_DESTINATION,
						VF_EXIT_POINT,
						VF_ROUTE,
						VF_MIN_MAX,
						VF_ODD_EVEN,
						VF_SUFFIX,
						VF_RESTRICTIONS,
						VF_WARNINGS,
						VF_BANS
					},
					"Blocked because SID data entry is invalid.");
			}
			else {
				constraints = FindArrayMember(*matched_sid, "constraints");
				if (!constraints || constraints->Empty()) {
					SetField_(validationResult, VF_SID, "SID Data Invalid",
						"SID data entry has no valid constraints array.");

					SetBlockedFields_(validationResult,
						{
							VF_DESTINATION,
							VF_EXIT_POINT,
							VF_ROUTE,
							VF_MIN_MAX,
							VF_ODD_EVEN,
							VF_SUFFIX,
							VF_RESTRICTIONS,
							VF_WARNINGS,
							VF_BANS
						},
						"Blocked because SID constraints are invalid.");
				}
				else {
					LOG_TRACE("Found matching {} route at index {}. Constraints count: {}",
						is_non_sid_departure ? "non-SID" : row.sid,
						sid_index,
						constraints->Size());

					usable_sid_found = true;

					if (is_non_sid_departure) {
						SetField_(validationResult, VF_SID, "Passed", "Non-SID Route.");
					}
					else {
						SetField_(validationResult, VF_SID, "Passed", "SID - " + row.sid + ".");
					}
				}
			}
		}
	}
	
	// ----------------------------------------------------------
	// 10. Constraint / restriction processing
	// ----------------------------------------------------------
	int round = 0;
	std::vector<bool> validity;
	std::vector<bool> new_validity;
	std::vector<std::string> route_advisories;
	std::vector<ExitPointDiagnostic> exit_diagnostics;
	bool exit_check_passed = false;
	std::vector<size_t> direction_input_successes;
	std::vector<size_t> restriction_input_successes;
	std::vector<size_t> minmax_input_successes;
	SidRestrictionResult sid_restriction_result{};
	RestrictionFailureFlags constraint_restriction_fails{};
	bool warn = false;
	bool sid_level_time_advisory = false;
	bool sid_level_pass = true;
	bool sid_level_failure_can_be_overridden = false;
	bool rounds_ran = false;

	auto CollectSuccesses = [&](const std::vector<bool>& flags) {
		std::vector<size_t> successes;
		successes.reserve(flags.size());
		for (size_t i = 0; i < flags.size(); ++i) {
			if (flags[i]) {
				successes.push_back(i);
			}
		}
		return successes;
		};

	// If we have a usable SID/non-SID route with constraints,
	// attempt to validate against those constraints.
	if (usable_sid_found && matched_sid && constraints) {
		const auto* sidLvlRestrictions = FindArrayMember(*matched_sid, "restrictions");
		if (sidLvlRestrictions) {

			for (rapidjson::SizeType i = 0; i < sidLvlRestrictions->Size(); ++i) {
				const auto& r = (*sidLvlRestrictions)[i];

				LOG_TRACE("SID restriction [{}]: suffix={} types={} route={} start={} end={} alt={}",
					i,
					FindMemberValue(r, "suffix") != nullptr,
					FindMemberValue(r, "types") != nullptr,
					FindMemberValue(r, "route") != nullptr,
					FindMemberValue(r, "start") != nullptr,
					FindMemberValue(r, "end") != nullptr,
					FindMemberValue(r, "alt") != nullptr);
			}

			sid_restriction_result = EvaluateSidRestrictions_(row, *sidLvlRestrictions);

			sid_level_failure_can_be_overridden =
				sid_restriction_result.any_applicable &&
				!sid_restriction_result.passed &&
				SidLevelFailureCanBeOverriddenByConstraint_(row, *sidLvlRestrictions);

			sid_level_time_advisory =
				sid_restriction_result.passed &&
				sid_restriction_result.any_applicable &&
				MatchingSidRestrictionHasTimeWindow_(row, *sidLvlRestrictions);

			LOG_TRACE("SID-Level Restrictions: has_restrictions={} any_applicable={} passed={} fails: suffix={} type={} time={} banned={}",
				sid_restriction_result.has_restrictions,
				sid_restriction_result.any_applicable,
				sid_restriction_result.passed,
				sid_restriction_result.fails.suffix,
				sid_restriction_result.fails.type,
				sid_restriction_result.fails.time,
				sid_restriction_result.fails.banned);

			// Continue into normal constraint evaluation if:
			// 1) a SID-level restriction passed, or
			// 2) SID-level restrictions exist, but none are applicable to this flight.
			/*sid_level_pass = sid_restriction_result.passed ||
				!sid_restriction_result.any_applicable;*/

			sid_restriction_result = EvaluateSidRestrictions_(row, *sidLvlRestrictions);

			sid_level_failure_can_be_overridden =
				sid_restriction_result.any_applicable &&
				!sid_restriction_result.passed &&
				SidLevelFailureCanBeOverriddenByConstraint_(row, *sidLvlRestrictions);

			sid_level_pass =
				sid_restriction_result.passed ||
				!sid_restriction_result.any_applicable ||
				sid_level_failure_can_be_overridden;

		}
		else {
			sid_restriction_result.has_restrictions = false;
			sid_restriction_result.any_applicable = false;
			sid_restriction_result.passed = true;
			sid_level_pass = true;
		}

		if (sid_level_pass) {
			validity.assign(constraints->Size(), true);
			rounds_ran = true;
			while (round < 7) {
				new_validity.clear();
				switch (round) {
				case 0:
					new_validity = checkDestination(*constraints, row.destination, validity);
					break;

				case 1:
					new_validity = syntax_ok ? checkExitPoint(*constraints, row.extracted_points, validity) : validity;
					if (syntax_ok) {
						exit_check_passed = std::any_of(new_validity.begin(), new_validity.end(), [](bool v) { return v; });
						// Capture before later rounds discard candidates (ADR-004).
						exit_diagnostics = BuildExitPointDiagnostics_(airport, row, *constraints, new_validity);
					}
					break;

				case 2:
					restriction_input_successes = CollectSuccesses(validity);

					new_validity = CheckConstraintRestrictions_(row, *constraints,
						constraint_restriction_fails,
						validity);
					break;

				case 3:
					new_validity = syntax_ok ? checkRoute(*constraints, normalised_route, validity, &route_advisories) : validity;
					break;

				case 4:
					minmax_input_successes = CollectSuccesses(validity); 
					new_validity = checkMinMax(*constraints, row.rfl, validity);
					break;

				case 5:
					direction_input_successes = CollectSuccesses(validity); 
					new_validity = checkDirection(*constraints, row.rfl, validity);
					break;

				case 6:
					new_validity = checkAlerts(*constraints, &warn, validity, row.rfl);
					break;

				}
				if (new_validity.empty()) {
					LOG_TRACE("{} validation produced empty validity vector on round{}",
						row.callsign, round);
					break;
				}

				auto count_true = [](const std::vector<bool>& v) {
					return static_cast<int>(std::count(v.begin(), v.end(), true));
					};

				const char* round_name = "";
				switch (round) {
				case 0: round_name = "destination"; break;
				case 1: round_name = "exit_point"; break;
				case 2: round_name = "constraint_restrictions"; break;
				case 3: round_name = "route"; break;
				case 4: round_name = "min_max"; break;
				case 5: round_name = "direction"; break;
				case 6: round_name = "alerts"; break;
				}
				LOG_TRACE("{} round {} ({}): in={} out={}",
					row.callsign, round, round_name,
					count_true(validity), count_true(new_validity));

				if (std::all_of(new_validity.begin(), new_validity.end(), [](bool v) { return !v; })) {
					LOG_TRACE("{} validation failed on round {}", row.callsign, round);
					break;
				}
				validity = new_validity;
				++round;

			}
		}
	}

	// ----------------------------------------------------------
	// 11. Output generation
	// ----------------------------------------------------------
	if (rounds_ran && matched_sid && constraints) {
		std::vector<size_t> successes = CollectSuccesses(validity);

		const std::string constraint_time_window_text =
			(round == 7)
			? MatchingConstraintRestrictionTimeWindowText_(row,*constraints, successes, normalised_route)
			: "";

		const bool constraint_time_advisory =
			!constraint_time_window_text.empty();

		auto RestrictionBanOutputForSuccesses = [&]() -> std::string {
			std::vector<std::string> bans;

			for (size_t each : successes) {
				if (each >= constraints->Size()) {
					continue;
				}

				const auto& condition =
					(*constraints)[static_cast<rapidjson::SizeType>(each)];

				if (!condition.IsObject()) {
					continue;
				}

				const auto* restrictionArr = FindArrayMember(condition, "restrictions");
				if (!restrictionArr || restrictionArr->Empty()) {
					continue;
				}

				for (const auto& restriction : restrictionArr->GetArray()) {
					if (!restriction.IsObject()) {
						continue;
					}

					RestrictionFailureFlags fails{};

					if (!RestrictionObjectMatches_(row, restriction, fails)) {
						continue;
					}

					const auto* bannedValue = FindMemberValue(restriction, "banned");
					if (!bannedValue || !bannedValue->IsBool() || !bannedValue->GetBool()) {
						continue;
					}

					const auto* altArr = FindArrayMember(restriction, "alt");
					if (altArr && !altArr->Empty()) {
						for (const auto& alt : altArr->GetArray()) {
							if (alt.IsString()) {
								bans.push_back(alt.GetString());
							}
						}
					}
					else {
						bans.push_back("Route is prohibited by restriction.");
					}
				}
			}

			std::sort(bans.begin(), bans.end());
			bans.erase(std::unique(bans.begin(), bans.end()), bans.end());

			if (bans.empty()) {
				return {};
			}

			std::string out = "Route Banned: ";
			for (const auto& ban : bans) {
				out += ban + RESULT_SEP;
			}

			out.erase(out.size() - RESULT_SEP.size());
			out += ".";
			return out;
			};

		const std::string restriction_ban_text = RestrictionBanOutputForSuccesses();
		const bool has_restriction_ban = !restriction_ban_text.empty();

		LOG_TRACE("{} SID-level final check: passed={} applicable={} overrideable={}",
			row.callsign,
			sid_restriction_result.passed,
			sid_restriction_result.any_applicable,
			sid_level_failure_can_be_overridden);

		if (!sid_restriction_result.passed &&
			sid_restriction_result.any_applicable &&
			!sid_level_failure_can_be_overridden)
		{
			const std::string text =
				"Failed " +
				RestrictionsOutput(*matched_sid,
					row,
					sid_restriction_result.fails.type,
					sid_restriction_result.fails.time,
					sid_restriction_result.fails.banned,
					successes);

			SetField_(validationResult, VF_RESTRICTIONS,
				"Failed Restrictions.",
				text);

			validationResult.status = ValidationStatus::Failed;
			validationResult.passed = false;
			validationResult.itemString = "RST";

			LOG_TRACE("{} hard SID-level restriction failure reapplied after constraint checks",
				row.callsign);

			return validationResult;
		}
		
		const bool route_failure_due_to_time_restriction =
			round == 3 &&
			constraint_restriction_fails.time &&
			RouteWouldMatchConstraintRejectedByTime_(
				row,
				*constraints,
				restriction_input_successes,
				normalised_route);

		switch (round) {
		case 7:
		{
			if (has_restriction_ban) {
				SetField_(validationResult, VF_BANS,
					"Route Ban Present.",
					restriction_ban_text);
			}
			else {
				SetField_(validationResult, VF_BANS,
					"No Route Ban.",
					"No Route Ban.");
			}
		}
		[[fallthrough]];

		case 6:
		{
			if (warn || sid_level_time_advisory || constraint_time_advisory) {

				std::string warning_text;

				if (warn) {
					warning_text = WarningsOutput(
						*constraints,
						successes,
						row.route_points,
						row.destination,
						row.rfl);
				}

				if (sid_level_time_advisory) {
					if (!warning_text.empty() &&
						warning_text.back() != ' ') {
						warning_text += " ";
					}

					std::string window_text;

					if (const auto* sidLvlRestrictions =
						FindArrayMember(*matched_sid, "restrictions")) {
						window_text =
							MatchingSidRestrictionTimeWindowText_(row, *sidLvlRestrictions);
					}

					if (!window_text.empty()) {
						warning_text +=
							"Valid per filed EOBT. Confirm actual departure time if operating outside "
							+ window_text + ".";
					}
					else {
						warning_text +=
							"Valid per filed EOBT. Confirm actual departure time if operating outside the permitted time window.";
					}
				}

				if (constraint_time_advisory) {
					if (!warning_text.empty() &&
						warning_text.back() != ' ') {
						warning_text += " ";
					}

					warning_text +=
						"Valid per filed EOBT. Confirm actual departure time if operating outside "
						+ constraint_time_window_text + ".";
				}

				SetField_(validationResult,
					VF_WARNINGS,
					"Warnings Present.",
					warning_text);
			}
			else {
				SetField_(validationResult,
					VF_WARNINGS,
					"No Warnings.",
					"No Warnings.");
			}

			if (round == 6) {
				std::string ban_text =
					BansOutput(*constraints,
						successes,
						row.route_points,
						row.destination,
						row.rfl);

				if (has_restriction_ban) {
					if (!ban_text.empty() &&
						ban_text.find(NO_RESULTS) == std::string::npos) {
						ban_text += " ";
					}
					else {
						ban_text.clear();
					}

					ban_text += restriction_ban_text;
				}

				SetField_(validationResult,
					VF_BANS,
					"Route Ban Present.",
					ban_text);
			}

			SetField_(validationResult,
				VF_ODD_EVEN,
				"Passed",
				"Passed " + DirectionOutput(*constraints, successes));
		}
		[[fallthrough]];

		case 5:
		{
			if (round == 5) {
				std::set<std::string> required_dirs;

				const auto direction_successes =
					!direction_input_successes.empty()
					? direction_input_successes
					: successes;

				for (size_t idx : direction_successes) {
					if (idx >= constraints->Size()) {
						continue;
					}

					const auto& cond = (*constraints)[static_cast<rapidjson::SizeType>(idx)];
					const auto* dirObj = FindMemberValue(cond, "dir");

					if (!dirObj || !dirObj->IsString()) {
						continue;
					}

					std::string dir = to_upper(std::string(dirObj->GetString()));

					if (dir == EVEN_DIRECTION) {
						required_dirs.insert("Even");
					}
					else if (dir == ODD_DIRECTION) {
						required_dirs.insert("Odd");
					}
				}

				std::string required_text = "Any";
				if (!required_dirs.empty()) {
					required_text = fmt::format("{}", fmt::join(required_dirs, " or "));
				}

				SetField_(validationResult, VF_ODD_EVEN,
					"Failed Odd-Even Rule.",
					"Failed Odd-Even Rule. Required: " + required_text + ".");
			}

			SetField_(validationResult, VF_MIN_MAX, "Passed",
				"Passed " + MinMaxOutput(*constraints, successes));
		}
		[[fallthrough]];

		case 4:
		{
			if (round == 4) {
				const std::string text =
					LevelFailureDetail_(*constraints, minmax_input_successes, row);

				SetField_(validationResult, VF_MIN_MAX, "Failed MIN_MAX.", text);
			}

			SetField_(validationResult, VF_ROUTE, "Passed",
				"Passed Route. " +
				RouteOutput(*constraints, row.route_points, row.destination, row.rfl, true));
		}
		[[fallthrough]];

		case 3:
		{
			if (round == 3 && syntax_ok) {
				if (route_failure_due_to_time_restriction) {
					std::vector<size_t> matching_route_candidates;

					for (size_t idx : restriction_input_successes) {
						if (idx >= constraints->Size()) {
							continue;
						}

						const auto& constraint = (*constraints)[idx];
						const auto* routeArr = FindArrayMember(constraint, "route");

						if (!routeArr || routeArr->Empty()) {
							continue;
						}

						if (routeContains(normalised_route, *routeArr, nullptr)) {
							matching_route_candidates.push_back(idx);
						}
					}

					const std::string text =
						"Failed " +
						RestrictionsOutput(*matched_sid,
							row,
							false,
							true,
							false,
							matching_route_candidates);

					SetField_(validationResult,
						VF_RESTRICTIONS,
						"Failed Restrictions.",
						text);
				}
				else {
					std::string text = "Failed Route. ";

					// On a route failure the loop breaks before assigning the failed
					// route mask, so successes still contains the preceding survivors.
					// Pass those indices directly; raw speed/level suffixes must not
					// trigger a fresh point search or a broader fallback (ARC958).
					const rapidjson::Value no_sid_restrictions;
					const auto* restrictions = FindArrayMember(*matched_sid, "restrictions");
					const auto& suggestion_restrictions =
						restrictions ? *restrictions : no_sid_restrictions;

					const RouteMismatchDetail mismatch =
						FindBestRouteMismatch_(*constraints,
							successes,
							row,
							suggestion_restrictions,
							normalised_route);

					const std::string mismatch_text = RouteMismatchText_(mismatch);

					if (!mismatch_text.empty()) {
						text += mismatch_text + " ";
					}

					text += RouteOutputShort_(*constraints,
						successes,
						row,
						suggestion_restrictions,
						2);

					SetField_(validationResult,
						VF_ROUTE,
						"Failed Route.",
						text);

					for (const auto& advisory : route_advisories) {
						LOG_TRACE("Route advisory for '{}': {}", row.callsign, advisory);
					}
				}
			}

			if (!route_failure_due_to_time_restriction) {
				SetField_(validationResult,
					VF_RESTRICTIONS,
					"Passed",
					"SID Restrictions: Passed.");
			}

			SetField_(validationResult,
				VF_SUFFIX,
				"Passed",
				"Valid " + SuffixOutput(*matched_sid, successes));
		}
		[[fallthrough]];

		case 2:
		{
			if (round == 2) {
				if (constraint_restriction_fails.suffix) {
					const std::string text = "Invalid " + SuffixOutput(*matched_sid, successes);
					SetField_(validationResult, VF_SUFFIX, "Failed Suffix Restriction.", text);
				}
				else {
					const std::vector<size_t>& restriction_output_candidates =
						!restriction_input_successes.empty()
						? restriction_input_successes
						: successes;

					const std::string text =
						"Failed " +
						RestrictionsOutput(*matched_sid,
							row,
							constraint_restriction_fails.type,
							constraint_restriction_fails.time,
							constraint_restriction_fails.banned,
							restriction_output_candidates);

					SetField_(validationResult, VF_RESTRICTIONS, "Failed Restrictions.", text);
					SetField_(validationResult, VF_SUFFIX, "Passed",
						"Valid " + SuffixOutput(*matched_sid, restriction_output_candidates));
				}
			}

			if (syntax_ok) {
				SetField_(validationResult, VF_EXIT_POINT, "Passed",
					"Passed " + ExitPointOutput(airport, row.extracted_points));
			}
		}
		[[fallthrough]];

		case 1:
		{
			if (round == 1 && syntax_ok) {
				std::string summary, full;
				for (const auto& diagnostic : exit_diagnostics) {
					if (!summary.empty()) { summary += "; "; full += " "; }
					summary += diagnostic.summary;
					full += diagnostic.full;
				}
				SetField_(validationResult, VF_EXIT_POINT, summary, full);
				validationResult.fields[VF_EXIT_POINT].failure = true;
				validationResult.fields[VF_EXIT_POINT].prefer_summary = true;
			}

			SetField_(validationResult, VF_DESTINATION, "Passed",
				"Passed " + DestinationOutput(airport, row.destination));
		}
		[[fallthrough]];

		case 0:
		{
			if (round == 0) {
				const std::string text =
					"Failed " + DestinationOutput(airport, row.destination);
				SetField_(validationResult, VF_DESTINATION, "Failed Destination", text);
			}
			break;
		}

		default:
			break;
		}
	}
	else if (usable_sid_found && matched_sid && constraints) {
		if (sid_restriction_result.fails.suffix) {
			const std::string text = "Invalid " + SuffixOutput(*matched_sid);

			SetField_(validationResult, VF_SUFFIX, "Invalid Suffix.", text);
		}
		else {
			SetField_(validationResult, VF_SUFFIX, "Passed",
				"Valid " + SuffixOutput(*matched_sid));

			const std::string text =
				"Failed " + RestrictionsOutput(*matched_sid,
					row,
					sid_restriction_result.fails.type,
					sid_restriction_result.fails.time,
					sid_restriction_result.fails.banned);

			const bool hard_sid_restriction_failure =
				sid_restriction_result.fails.type ||
				sid_restriction_result.fails.banned;

			if (hard_sid_restriction_failure) {
				SetField_(validationResult, VF_RESTRICTIONS,
					"Failed Restrictions.", text);
			}
			else {
				SetField_(validationResult, VF_RESTRICTIONS,
					"Restriction Advisory.", text);
			}
		}
	}

	// ----------------------------------------------------------
	// 12. Fill any remaining unset fields
	// ----------------------------------------------------------
	SetFieldIfUnset_(validationResult, VF_ORIGIN, "Not Checked",
		"Origin not checked due to earlier validation gating.");

	SetFieldIfUnset_(validationResult, VF_DESTINATION, "Not Checked",
		"Destination not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_EXIT_POINT, "Not Checked",
		"Exit point not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_ROUTE, "Not Checked",
		"Route not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_MIN_MAX, "Not Checked",
		"Level constraints not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_ODD_EVEN, "Not Checked",
		"Odd/even constraints not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_SUFFIX, "Not Checked",
		"Suffix not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_RESTRICTIONS, "Not Checked",
		"Restrictions not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_WARNINGS, "Not Checked",
		"Warnings not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_BANS, "Not Checked",
		"Bans not checked due to earlier validation failure.");

	SetFieldIfUnset_(validationResult, VF_SYNTAX, "Not Checked",
		"Syntax not checked due to earlier validation failure.");

	if (!route_advisories.empty()) {
		std::string warning_text = "Route advisory: ";

		for (const auto& warning : route_advisories) {
			warning_text += warning + RESULT_SEP;
		}

		warning_text.erase(warning_text.size() - RESULT_SEP.size());
		warning_text += ".";

		SetField_(validationResult,
			VF_WARNINGS,
			"Warnings Present.",
			warning_text);
	}

	// Append after other warnings so a later route/level failure cannot hide this advisory.
	if (exit_check_passed) {
		for (const auto& diagnostic : exit_diagnostics) {
			auto& warning = validationResult.fields[VF_WARNINGS];
			const bool existing = FieldNeedsAttention_(validationResult, VF_WARNINGS);
			const std::string summary = existing ? warning.summary + "; " + diagnostic.summary : diagnostic.summary;
			const std::string full = existing ? warning.full + " " + diagnostic.full : diagnostic.full;
			SetField_(validationResult, VF_WARNINGS, summary, full);
			warning.prefer_summary = true;
		}
	}

	FinalizeValidationResult_(validationResult);

	const std::string mnemonic =
		validationResult.itemString.empty() ? TagMnemonicFromResult_(validationResult)
		: validationResult.itemString;

	LOG_DEBUG("ValidateFlightPlan_: callsign='{}' engine_type='{}' result='{}' status={} sid='{}' dest='{}' route='{}'",
		row.callsign,
		row.engine_type,
		SummaryHeadingFromMnemonic_(mnemonic),
		static_cast<int>(validationResult.status),
		validationResult.fields[VF_SID].summary,
		validationResult.fields[VF_DESTINATION].summary,
		validationResult.fields[VF_ROUTE].summary);

	return validationResult;
}

CVFPCPlugin::ParsedFlightPlanData
CVFPCPlugin::CParseFlightPlanData_(const EuroScopePlugIn::CFlightPlan& flightPlan) const
{
	ParsedFlightPlanData data;

	data.eobt = flightPlan.GetFlightPlanData().GetEstimatedDepartureTime();
	data.origin = to_upper(flightPlan.GetFlightPlanData().GetOrigin());
	data.destination = to_upper(flightPlan.GetFlightPlanData().GetDestination());
	data.rfl = flightPlan.GetFlightPlanData().GetFinalAltitude();
	data.rawroute = flightPlan.GetFlightPlanData().GetRoute();
	trim(data.rawroute);
	data.route = split(data.rawroute, ' ');
	data.route.erase(std::remove_if(data.route.begin(), data.route.end(),
		[](const std::string& s) { return s.empty(); }), data.route.end());

	for (auto& token : data.route) {
		token = to_upper(token);
	}
	EuroScopePlugIn::CFlightPlanExtractedRoute extracted = flightPlan.GetExtractedRoute();

	for (int i = 0; i < extracted.GetPointsNumber(); ++i) {
		data.points.push_back(extracted.GetPointName(i));
	}

	data.sid = to_upper(flightPlan.GetFlightPlanData().GetSidName());
	if (!data.sid.empty()) {
		erase(data.sid, '#');
		if (data.origin == "EGLL" && data.sid == "CHK") {
			data.first_wp = "CPT";
			data.sid_suffix = "CHK";
		}
		else {
			data.first_wp = data.sid.substr(0, data.sid.find_first_of
			("0123456789"));
			if (!data.first_wp.empty()) {
				data.first_wp = to_upper(data.first_wp);
			}

			if (!data.sid.empty()) {
				data.sid_suffix = std::string(1, data.sid.back());
			}
		}
	}
	return data;
}

bool CVFPCPlugin::TryFindSidIndex_(const rapidjson::Value& sids,
	const std::string& first_wp,
	size_t& pos) const
{
	pos = std::string::npos;

	if (!sids.IsArray() || sids.Empty() || first_wp.empty()) {
		return false;
	}
	for (rapidjson::SizeType i = 0; i < sids.Size(); ++i) {
		const auto& sid = sids[i];
		if (!sid.IsObject()) {
			continue;
		}

		const auto* constraints = FindArrayMember(sid, "constraints");
		if (!constraints) {
			continue;
		}

		const auto* pointVal = FindMemberValue(sid, "point");
		if (pointVal && pointVal->IsString() &&
			first_wp == pointVal->GetString()) {
			pos = i;
			return true;
		}

		const auto* aliases = FindArrayMember(sid, "aliases");
		if (!aliases) {
			continue;
		}

		for (rapidjson::SizeType j = 0; j < aliases->Size(); ++j) {
			const auto& alias = (*aliases)[j];
			if (alias.IsString() && first_wp == alias.GetString()) {
				pos = i;
				return true;
			}
		}
	}
	return false;
}

bool CVFPCPlugin::DoesSidOrRoutePointExist_(
	const rapidjson::Value& sids,
	const std::string& point) const
{
	if (!sids.IsArray() || sids.Empty() || point.empty()) {
		return false;
	}

	const std::string wanted = to_upper(point);

	for (rapidjson::SizeType i = 0; i < sids.Size(); ++i) {
		const auto& sid = sids[i];

		if (!sid.IsObject()) {
			continue;
		}

		const auto* constraints = FindArrayMember(sid, "constraints");
		if (!constraints) {
			continue;
		}

		const auto* pointVal = FindMemberValue(sid, "point");
		if (!pointVal || !pointVal->IsString()) {
			continue;
		}

		if (to_upper(pointVal->GetString()) == wanted) {
			return true;
		}
	}

	return false;
}

bool CVFPCPlugin::NormaliseAndValidateRouteSyntax_(std::vector<std::string>& route,
	const std::string& origin,
	const std::string& destination,
	const std::string& sid,
	const std::string& first_wp,
	std::string& outchk) const
{
	std::regex spdlvl("(N|M|K)[0-9]{3,4}((A|F)[0-9]{3}|(S|M)[0-9]{4})");
	std::regex spdlvlslash("\\/(N|M|K)[0-9]{3,4}((A|F)[0-9]{3}|(S|M)[0-9]{4})((A|F)[0-9]{3}|(S|M)[0-9]{4})?");
	std::regex icaorwy("[A-Z]{4}(\\/[0-9]{2}(L|C|R)?)?");
	std::regex sidstarrwy("[A-Z]{2,5}[0-9][A-Z](\\/[0-9]{2}(L|C|R)?)?");
	std::regex dctspdlvl("DCT\\/(N|M|K)[0-9]{3,4}((A|F)[0-9]{3}|(S|M)[0-9]{4})");
	std::regex awy("(U)?[A-Z][0-9]{1,3}([A-Z])?");
	bool success = true;
	bool repeat = false;
	std::vector<std::string> new_route;
	for (size_t i = 0; i < 5; ++i) {
		if (!success) break;

		if (route.empty()) {
			outchk = "No Route";
			return false;
		}

		switch (i) {
		case 0:
			if (std::regex_match(route.front(), spdlvl)) {
				route.erase(route.begin());
			}
			break;

		case 1:
			do {
				repeat = false;
				if (route.empty()) {
					outchk = "No Route";
					return false;
				}
				if (std::regex_match(route.front(), sidstarrwy) ||
					route.front() == "SID") {
					route.erase(route.begin());
					repeat = true;
				}
				else if (std::regex_match(route.front(), icaorwy)) {
					if (route.front().substr(0, 4) == origin) {
						route.erase(route.begin());
						repeat = true;
					}
					else {
						outchk = "Different Origin in Route";
						return false;
					}
				}
			} while (repeat);
			break;

		case 2:
			do {
				repeat = false;
				if (route.empty()) {
					outchk = "No Route";
					return false;
				}
				if (std::regex_match(route.back(), sidstarrwy) ||
					route.back() == "STAR") {
					route.pop_back();
					repeat = true;
				}
				else if (std::regex_match(route.back(), icaorwy)) {
					if (route.back().substr(0, 4) == destination) {
						route.pop_back();
						repeat = true;
					}
					else {
						outchk = "Different Destination in Route";
						return false;
					}
				}
			} while (repeat);
			break;

		case 3:
			new_route.clear();
			for (const auto& each : route) {
				if (std::regex_match(each, dctspdlvl)) {
					return false;
				}
				if (each == "DCT") {
					continue;
				}
				if (std::regex_match(each, awy)) {
					new_route.push_back(each);
					continue;
				}
				const size_t slash = each.find('/');
				if (slash == std::string::npos) {
					new_route.push_back(each);
					continue;
				}
				const std::string chng = each.substr(slash);
				if (std::regex_match(chng, spdlvlslash)) {
					new_route.push_back(each.substr(0, slash));
				}
				else {
					outchk = "Invalid Speed/Level Change";
					return false;
				}
			}
			route = std::move(new_route);
			break;

		case 4:
			if (!sid.empty()) {
				if (route.empty()) {
					outchk = "No Route";
					return false;
				}

				if (route.front() != first_wp) {
					outchk = "Route Not From First Waypoint";
					return false;
				}

				route.erase(route.begin());
			}
			break;
		}
	}
	return true;
}



bool CVFPCPlugin::IsIfrFlightPlan_(const EuroScopePlugIn::CFlightPlan& flightPlan) const {
	std::string fpType{ flightPlan.GetFlightPlanData().GetPlanType() };
	fpType = to_upper(fpType);
	return fpType == "I";
}

CVFPCPlugin::ValidationResult
CVFPCPlugin::MakePendingResult_(const std::string& callsign,
	const std::string& normal,
	const std::string& debug) const
{
	ValidationResult result = initialiseResults(callsign);

	SetPending_(result, "PDG");
	result.fields[VF_SID].summary = normal;
	result.fields[VF_SID].full = debug;
	return result;
}

// 8b. Validation result helpers.
void CVFPCPlugin::SetResultField(vector<vector<string>>& out,
	ValidationField field,
	const string& normal,
	const string& debug)
{
	out[0][field] = normal;
	out[1][field] = debug;
}

void CVFPCPlugin::SetResultBoth(vector<vector<string>>& out,
	ValidationField field,
	const string& text)
{
	out[0][field] = text;
	out[1][field] = text;
}

vector<vector<string>> CVFPCPlugin::ReturnWithField(vector<vector<string>>& out,
	ValidationField field,
	const string& normal,
	const string& debug)
{
	SetResultField(out, field, normal, debug);
	SetResultBoth(out, VF_STATUS, "Failed");
	return out;
}

vector<vector<string>> CVFPCPlugin::ReturnWithBoth(vector<vector<string>>& out,
	ValidationField field,
	const string& text)
{
	SetResultBoth(out, field, text);
	SetResultBoth(out, VF_STATUS, "Failed");
	return out;
}

// 8c. Active-airport session helpers
void CVFPCPlugin::OnAirportRunwayActivityChanged()
{
	if (!is_initialised || GetConnectionType() == EuroScopePlugIn::CONNECTION_TYPE_NO) return;
	try {
		RefreshDepartureAirports_();
	}
	catch (const std::exception& ex) {
		LOG_ERROR("Runway Activity airport scan failed: {}", ex.what());
		SendToConsole(vfpc::urgent, "Unable to read Runway Activity airport selections.");
	}
	catch (...) {
		LOG_ERROR("Runway Activity airport scan failed: unknown exception");
		SendToConsole(vfpc::urgent, "Unable to read Runway Activity airport selections.");
	}
}

bool CVFPCPlugin::IsDepartureAirportSelected_(const std::string& airport) const
{
	std::lock_guard<std::mutex> g(active_mtx_);
	return std::binary_search(departure_airports_.begin(), departure_airports_.end(), airport);
}

std::shared_ptr<const CVFPCPlugin::AirportValidationData>
CVFPCPlugin::AirportSnapshotFor_(const std::string& airport) const
{
	std::lock_guard<std::mutex> g(active_mtx_);
	const auto it = airport_snapshots_.find(airport);
	return it == airport_snapshots_.end() ? nullptr : it->second;
}

// Safe copy for validation/detail output.
std::string CVFPCPlugin::ControllerScopeDescription_() const
{
	std::lock_guard<std::mutex> g(active_mtx_);
	return controller_scope_description_;
}

// Read departure-active airports in the host callback and publish a complete scope.
void CVFPCPlugin::RefreshDepartureAirports_()
{
	last_departure_scan_ = std::chrono::steady_clock::now();
	std::vector<std::string> runway_airports;
	bool runway_activity_read = true;
	std::string scan_error;
	try {
		SelectActiveSectorfile();
		for (auto airport = SectorFileElementSelectFirst(EuroScopePlugIn::SECTOR_ELEMENT_AIRPORT);
			airport.IsValid();
			airport = SectorFileElementSelectNext(airport, EuroScopePlugIn::SECTOR_ELEMENT_AIRPORT)) {
			const char* name = airport.GetName();
			const bool departure = airport.IsElementActive(true);
			if (departure && name && *name) runway_airports.push_back(norm_icao(name));
		}
	}
	catch (const std::exception& ex) {
		runway_activity_read = false;
		scan_error = ex.what();
	}
	catch (...) {
		runway_activity_read = false;
		scan_error = "unknown exception";
	}
	// Never use a partial scan.
	if (!runway_activity_read) runway_airports.clear();
	std::sort(runway_airports.begin(), runway_airports.end());
	runway_airports.erase(std::unique(runway_airports.begin(), runway_airports.end()), runway_airports.end());

	std::vector<std::string> selected = std::move(runway_airports);
	std::string description = runway_activity_read
		? "Validation scope from departure Runway Activity."
		: fmt::format("Unable to read Runway Activity; validation paused: {}.", scan_error);
	description += selected.empty() ? " No airports selected for validation."
		: fmt::format(" Selected airports: {}.", fmt::join(selected, ", "));
	bool selection_changed, description_changed;
	{
		std::lock_guard<std::mutex> g(active_mtx_);
		selection_changed = !departure_selection_initialised_ || selected != departure_airports_;
		description_changed = description != controller_scope_description_;
		controller_scope_description_ = description;
		departure_selection_initialised_ = true;
		if (selection_changed) {
			departure_airports_ = selected;
			for (auto it = airport_snapshots_.begin(); it != airport_snapshots_.end();) {
				if (!std::binary_search(selected.begin(), selected.end(), it->first)) it = airport_snapshots_.erase(it);
				else ++it;
			}
		}
	}
	// Diagnostics are emitted only when the effective scope or explanation changes.
	if (description_changed) {
		if (runway_activity_read) LOG_INFO("Controller scope: {}", description);
		else LOG_ERROR("Controller scope: {}", description);
		SendToConsole(vfpc::urgent, "{}", description);
	}
	if (!selection_changed) {
		// Keep detailed OFF explanations current even if both scopes are empty.
		if (description_changed) RevalidateTrackedFlightPlans_("controller scope explanation changed");
		return;
	}
	airport_generation_.fetch_add(1, std::memory_order_acq_rel);
	if (airport_thread_.joinable()) airport_thread_.request_stop();
	airport_reload_requested_.store(!selected.empty(), std::memory_order_release);
	RevalidateTrackedFlightPlans_("controller scope selection changed");
}

// 8d. Flight-plan tracking helpers
FlightPlanRow CVFPCPlugin::BuildFlightPlanRow_(const EuroScopePlugIn::CFlightPlan& flightPlan) const
{
	FlightPlanRow row;
	
	row.callsign = flightPlan.GetCallsign();
	row.is_ifr = IsIfrFlightPlan_(flightPlan);
	row.aircraft_type = flightPlan.GetFlightPlanData().GetAircraftFPType();
	row.engine_type = flightPlan.GetFlightPlanData().GetEngineType();

	// NEW: EuroScope extracted/assigned departure runway
	row.departure_rwy = to_upper(flightPlan.GetFlightPlanData().GetDepartureRwy());

	const auto parsed = CParseFlightPlanData_(flightPlan);
	row.eobt = NormaliseEobt_(parsed.eobt);
	row.origin = parsed.origin;
	row.destination = parsed.destination;
	row.rfl = parsed.rfl;
	row.route = parsed.rawroute;
	row.route_points = parsed.route;
	row.extracted_points = parsed.points;

	for (auto& point : row.extracted_points) {
		point = to_upper(point);
	}

	row.sid = parsed.sid;
	row.sid_suffix = parsed.sid_suffix;
	row.first_waypoint = parsed.first_wp;

	// future navigation capability support
	row.remarks = flightPlan.GetFlightPlanData().GetRemarks();
	row.pbn = ExtractPbnFromRemarks(row.remarks);
	row.has_rnav1 = HasRnav1FromPbn(row.pbn);

	return row;
}

string CVFPCPlugin::BuildFlightPlanFingerprint_(const FlightPlanRow& row) const
{
	const std::string extracted_points =
		fmt::format("{}", fmt::join(row.extracted_points, " "));

	return row.callsign + "|" +
		row.eobt + "|" +
		row.origin + "|" +
		row.departure_rwy + "|" +
		row.destination + "|" +
		row.route + "|" +
		extracted_points + "|" +
		row.sid + "|" +
		row.sid_suffix + "|" +
		row.first_waypoint + "|" +
		row.aircraft_type + "|" +
		row.engine_type + "|" +
		std::to_string(row.rfl) + "|" +
		(row.is_ifr ? "I" : "V");
}

void CVFPCPlugin::EngineTypeDiagnosticState::Observe(
	const FlightPlanRow& row, int threshold)
{
	if (threshold <= 0 || warning_emitted || known_type_seen || row.callsign.empty()) {
		return;
	}

	// A known engine type is evidence that the aircraft lookup is functioning.
	// Never count the hypothetical engine types used by validation.
	if (row.engine_type == "P" || row.engine_type == "T" ||
		row.engine_type == "J" || row.engine_type == "E") {
		known_type_seen = true;
		unknown_aircraft_types.clear();
		return;
	}
	if (row.engine_type != "?") return;

	// Count distinct usable filed aircraft designators, not callsigns or
	// repeated tag callbacks. Exclude blank/unknown/ZZZZ placeholders.
	std::string designator = to_upper(row.aircraft_type);
	const auto first = designator.find_first_not_of(" \t\r\n");
	if (first == std::string::npos) return;
	const auto last = designator.find_last_not_of(" \t\r\n");
	designator = designator.substr(first, last - first + 1);
	if (designator == "ZZZZ" || designator.size() < 2 || designator.size() > 4 ||
		!std::all_of(designator.begin(), designator.end(), [](char ch) {
			return (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
		})) {
		return;
	}
	unknown_aircraft_types.insert(std::move(designator));
}

std::size_t CVFPCPlugin::EngineTypeDiagnosticState::TakeWarningCount(int threshold)
{
	if (threshold <= 0 || warning_emitted || known_type_seen ||
		unknown_aircraft_types.size() < static_cast<std::size_t>(threshold)) {
		return 0;
	}

	const auto count = unknown_aircraft_types.size();
	warning_emitted = true;
	unknown_aircraft_types.clear();
	return count;
}

void CVFPCPlugin::MaybeWarnUnknownEngineTypes_()
{
	std::size_t count = 0;
	{
		std::lock_guard<std::mutex> g(tracked_flightplans_mtx_);
		count = engine_type_diagnostic_.TakeWarningCount(
			plugin_config_.unknown_engine_type_warning_threshold);
	}
	if (count == 0) return;

	// Notify from the coordinator, never from a tag callback or under a lock.
	const auto message = fmt::format(
		"EuroScope has returned an unknown engine type for all {} distinct aircraft "
		"designators sampled. This may indicate an aircraft data configuration issue. "
		"Please check that ICAO_Aircraft.txt is correctly configured.",
		count);
	LOG_WARN("{}", message);
	SendToConsole(vfpc::urgent, "{}", message);
}

void CVFPCPlugin::ProcessTrackedFlightPlan_(const FlightPlanRow& row)
{
	const bool observe_engine_type =
		plugin_config_.unknown_engine_type_warning_threshold > 0 &&
		GetConnectionType() != EuroScopePlugIn::CONNECTION_TYPE_NO;
	const auto now = std::chrono::steady_clock::now();
	const std::string fingerprint = BuildFlightPlanFingerprint_(row);

	bool should_validate = false;

	{
		std::lock_guard<std::mutex> g(tracked_flightplans_mtx_);
		if (observe_engine_type) {
			engine_type_diagnostic_.Observe(row,
				plugin_config_.unknown_engine_type_warning_threshold);
		}
		auto it = tracked_flightplans_.find(row.callsign);
		if (it == tracked_flightplans_.end())
		{
			TrackedFlightPlan tracked;
			tracked.fingerprint = fingerprint;
			tracked.last_seen = now;
			tracked.last_row = row;

			LOG_INFO(
				"Flight plan first seen: callsign='{}' origin='{}' departure_rwy='{}' destination='{}' eobt='{}' sid='{}' route='{}' rfl={} aircraft='{}' type='{}'",
				row.callsign,
				row.origin,
				row.departure_rwy,
				row.destination,
				row.eobt,
				row.sid,
				row.route,
				row.rfl,
				row.aircraft_type,
				row.engine_type
			);

			tracked_flightplans_[row.callsign] = std::move(tracked);
			should_validate = true;
		}
		else
		{
			it->second.last_seen = now;
			const bool changed = (it->second.fingerprint != fingerprint);
			if (changed)
			{
				it->second.fingerprint = fingerprint;

				{
					std::lock_guard<std::mutex> og(controller_override_mtx_);
					controller_override_callsigns_.erase(row.callsign);
				}

				it->second.last_row = row;
				LOG_INFO(
					"Flight plan changed: callsign='{}' origin='{}' departure_rwy='{}' destination='{}' eobt='{}' sid='{}' route='{}' rfl={} aircraft='{}' type='{}'",
					row.callsign,
					row.origin,
					row.departure_rwy,
					row.destination,
					row.eobt,
					row.sid,
					row.route,
					row.rfl,
					row.aircraft_type,
					row.engine_type
				);
				should_validate = true;
			}
			// A runway-pending result remains valid for this fingerprint.
			// Runway assignment changes the fingerprint; snapshot publication
			// separately revalidates tracked flights. Neither needs tag retries.
			else if (!it->second.last_result.ready &&
				!(it->second.last_result.status == ValidationStatus::Pending &&
					row.departure_rwy.empty())) {
				should_validate = true;
			}
		}
	}
	if (!should_validate) {
		return;
	}

	auto result = ValidateFlightPlan_(row);
	result.itemString = TagMnemonicFromResult_(result);
	StoreAndLogValidationResult_(row, std::move(result));
}

void CVFPCPlugin::StoreAndLogValidationResult_(const FlightPlanRow& row,
	ValidationResult result)
{
	// Use one fingerprint and log format for immediate and delayed validation.
	const std::string result_fingerprint =
		result.itemString + "|" +
		std::to_string(row.rfl) + "|" +
		result.fields[VF_STATUS].summary + "|" +
		result.fields[VF_SID].summary + "|" +
		result.fields[VF_DESTINATION].summary + "|" +
		result.fields[VF_EXIT_POINT].summary + "|" +
		result.fields[VF_ROUTE].summary + "|" +
		result.fields[VF_MIN_MAX].summary + "|" +
		result.fields[VF_ODD_EVEN].summary + "|" +
		result.fields[VF_SUFFIX].summary + "|" +
		result.fields[VF_RESTRICTIONS].summary + "|" +
		result.fields[VF_WARNINGS].summary + "|" +
		result.fields[VF_BANS].summary + "|" +
		result.fields[VF_SYNTAX].summary;

	std::lock_guard<std::mutex> g(tracked_flightplans_mtx_);
	auto it = tracked_flightplans_.find(row.callsign);
	if (it == tracked_flightplans_.end()) {
		return;
	}

	if (!it->second.has_logged_result ||
		it->second.last_logged_result_fingerprint != result_fingerprint)
	{
		LOG_INFO(
			"Validation result: callsign='{}' rfl='{}' result='{}' status='{}' sid='{}' dest='{}' exit='{}' route='{}' level='{}' odd_even='{}' restrictions='{}' warnings='{}' bans='{}'",
			row.callsign,
			row.rfl,
			result.itemString,
			result.fields[VF_STATUS].summary,
			result.fields[VF_SID].summary,
			result.fields[VF_DESTINATION].summary,
			result.fields[VF_EXIT_POINT].summary,
			result.fields[VF_ROUTE].summary,
			result.fields[VF_MIN_MAX].summary,
			result.fields[VF_ODD_EVEN].summary,
			result.fields[VF_RESTRICTIONS].summary,
			result.fields[VF_WARNINGS].summary,
			result.fields[VF_BANS].summary
		);

		it->second.last_logged_result_fingerprint = result_fingerprint;
		it->second.has_logged_result = true;
	}

	it->second.last_result = std::move(result);
}

void CVFPCPlugin::RevalidateTrackedFlightPlans_(const char* reason)
{
	std::vector<FlightPlanRow> rows;

	{
		std::lock_guard<std::mutex> g(tracked_flightplans_mtx_);

		rows.reserve(tracked_flightplans_.size());

		for (const auto& [callsign, tracked] : tracked_flightplans_) {
			rows.push_back(tracked.last_row);
		}
	}

	LOG_INFO("Revalidating {} tracked flight plan(s): {}",
		rows.size(),
		reason ? reason : "airport data changed");

	std::size_t errors = 0;

	for (const auto& row : rows) {
		try {
			auto result = ValidateFlightPlan_(row);
			result.itemString = TagMnemonicFromResult_(result);
			StoreAndLogValidationResult_(row, std::move(result));
		}
		catch (const std::exception& ex) {
			++errors;
			LOG_ERROR("Revalidation failed: callsign='{}' error='{}'",
				row.callsign, ex.what());
		}
		catch (const std::string& ex) {
			++errors;
			LOG_ERROR("Revalidation failed: callsign='{}' error='{}'",
				row.callsign, ex);
		}
		catch (...) {
			++errors;
			LOG_ERROR("Revalidation failed: callsign='{}' unknown error",
				row.callsign);
		}
	}

	// Distinguish a completed batch from one interrupted before all rows were attempted.
	LOG_INFO("Revalidation completed: attempted={} errors={}", rows.size(), errors);
}

void CVFPCPlugin::PruneTrackedFlightPlans_()
{
	const auto now = std::chrono::steady_clock::now();
	constexpr auto timeout = std::chrono::seconds(10);

	std::lock_guard<std::mutex> g(tracked_flightplans_mtx_);
	for (auto it = tracked_flightplans_.begin(); it != tracked_flightplans_.end(); ) {
		if (now - it->second.last_seen > timeout)
		{
			LOG_TRACE("Removing stale flight plan '{}'", it->first);
			it = tracked_flightplans_.erase(it);
		}
		else
		{
			++it;
		}
	}
}

void CVFPCPlugin::ResetTrackedFlightPlans_()
{
	{
		std::lock_guard<std::mutex> g(tracked_flightplans_mtx_);
		tracked_flightplans_.clear();
		engine_type_diagnostic_ = {};
	}

	{
		std::lock_guard<std::mutex> g(checks_disabled_mtx_);
		checks_disabled_callsigns_.clear();
	}
}

// 8e. Validation result helpers
void CVFPCPlugin::SetPending_(ValidationResult& result, const std::string& text) const
{
	result.ready = false;
	result.passed = false;
	result.status = ValidationStatus::Pending;
	result.itemString = text.empty() ? "PDG" : text;
	result.fields[VF_STATUS].summary = "Pending";
	result.fields[VF_STATUS].full = "Pending";
}

void CVFPCPlugin::SetPassed_(ValidationResult& result, const std::string& text) const
{
	result.ready = true;
	result.passed = true;
	result.status = ValidationStatus::Passed;
	result.itemString = text;
	result.fields[VF_STATUS].summary = "Passed";
	result.fields[VF_STATUS].full = "Passed";
}

void CVFPCPlugin::SetFailed_(ValidationResult& result, const std::string& text) const
{
	result.ready = true;
	result.passed = false;
	result.status = ValidationStatus::Failed;
	result.itemString = text;
	result.fields[VF_STATUS].summary = "Failed";
	result.fields[VF_STATUS].full = "Failed";
}

void CVFPCPlugin::SetNotChecked_(ValidationResult& result, const std::string& text) const
{
	result.ready = true;
	result.passed = false;
	result.status = ValidationStatus::NotChecked;
	result.itemString = text;
	result.fields[VF_STATUS].summary = "Not Checked";
	result.fields[VF_STATUS].full = "Not Checked";
}

void CVFPCPlugin::SetField_(ValidationResult& result,
	ValidationField field,
	const std::string& normal,
	const std::string& debug) const
{
	result.fields[field].summary = normal;
	result.fields[field].full = debug;
	result.fields[field].failure = false;
	result.fields[field].prefer_summary = false;
}

void CVFPCPlugin::SetFieldIfUnset_(ValidationResult& result,
	ValidationField field,
	const std::string& normal,
	const std::string& debug) const
{
	if (result.fields[field].summary == "-" || result.fields[field].summary.empty()) {
		result.fields[field].summary = normal;
		result.fields[field].full = debug;
	}
}

void CVFPCPlugin::SetBlockedFields_(ValidationResult& result,
	std::initializer_list<ValidationField> fields,
	const std::string& reason) const
{
	for (ValidationField field : fields) {
		SetFieldIfUnset_(result, field, "Not Checked", reason);
	}
}

bool CVFPCPlugin::FieldIndicatesFailure_(const ValidationResult::Field& field) const
{
	if (field.failure) return true;
	if (field.summary == "ERR") return true;
	if (field.summary.rfind("Failed", 0) == 0) return true;
	if (field.summary == "Invalid Syntax") return true;
	if (field.summary == "Route Ban Present.") return true;
	if (field.summary == "No SIDs") return true;
	if (field.summary == "SID Required") return true;
	if (field.summary == "SID Not Found") return true;
	if (field.summary == "SID Data Invalid") return true;
	if (field.summary == "Invalid Suffix.") return true;
	return false;
}

void CVFPCPlugin::FinalizeValidationResult_(ValidationResult& result) const
{
	bool any_failure = false;
	bool any_pending = false;

	for (size_t i = 0; i < VF_FIELD_COUNT; ++i) {
		if (i == VF_CALLSIGN || i == VF_STATUS) {
			continue;
		}

		if (FieldIndicatesFailure_(result.fields[i])) {
			any_failure = true;
		}

		const std::string& summary = result.fields[i].summary;
		if (summary == "Loading" || summary == "Pending" || summary == "...") {
			any_pending = true;
		}
	}

	result.ready = true;

	if (any_failure) {
		result.status = ValidationStatus::Failed;
		result.passed = false;
		result.fields[VF_STATUS].summary = "Failed";
		result.fields[VF_STATUS].full = "Failed";
	}
	else if (any_pending) {
		result.status = ValidationStatus::Pending;
		result.passed = false;
		result.fields[VF_STATUS].summary = "Pending";
		result.fields[VF_STATUS].full = "Pending";
	}
	else {
		result.status = ValidationStatus::Passed;
		result.passed = true;
		result.fields[VF_STATUS].summary = "Passed";
		result.fields[VF_STATUS].full = "Passed";
	}
}

bool CVFPCPlugin::IsUsefulSummaryText_(const std::string& text) const
{
	return !text.empty() &&
		text != "-" &&
		text != "OK" &&
		text != "Passed" &&
		text != "No Warnings." &&
		text != "No Route Ban." &&
		text != "Not Checked";
}

std::string CVFPCPlugin::SummaryDetail_(const ValidationResult& result, 
ValidationField field) const
{
	const auto& f = result.fields[field];

	if (!FieldNeedsAttention_(result, field)) {
		return {};
	}

	if (f.prefer_summary && IsUsefulSummaryText_(f.summary)) {
		return f.summary;
	}

	if (IsUsefulSummaryText_(f.full)) {
		return f.full;
	}

	if (IsUsefulSummaryText_(f.summary)) {
		return f.summary;
	}

	return {};
}

//==============================================================
// 9. Validation logic helpers
//==============================================================
bool CVFPCPlugin::RouteContainsAnyPoint_(const rapidjson::Value& arr, const std::vector<std::string>& route) const
{
	if (!arr.IsArray()) return false;

	for (const auto& point : route) {
		if (arrayContainsString(arr, point)) {
			return true;
		}
	}
	return false;
}

bool CVFPCPlugin::SidLevelRestrictionRouteMatches_(
	const rapidjson::Value& restrictedRoutes,
	const std::vector<std::string>& route,
	const std::string& firstWaypoint) const
{
	const std::string route_text = fmt::format("{}", fmt::join(route, " "));

	LOG_TRACE("SidLevelRestrictionRouteMatches_: called firstWaypoint='{}' route='{}' restrictedRoutes size={}",
		firstWaypoint,
		route_text,
		restrictedRoutes.IsArray() ? restrictedRoutes.Size() : 0);

	if (!restrictedRoutes.IsArray() || route.empty() || firstWaypoint.empty()) {
		return false;
	}

	const std::string sidPoint =
		StripRouteTokenSuffixForValidation_(firstWaypoint);

	for (size_t i = 0; i + 1 < route.size(); ++i) {
		if (route[i] != sidPoint) {
			continue;
		}

		std::vector<std::string> filed_after_sid;
		for (size_t j = i + 1; j < route.size(); ++j) {
			filed_after_sid.push_back(StripRouteTokenSuffixForValidation_(route[j]));
		}

		for (const auto& item : restrictedRoutes.GetArray()) {
			if (!item.IsString()) {
				continue;
			}

			std::vector<std::string> restricted_tokens =
				split(item.GetString(), ' ');

			restricted_tokens.erase(
				std::remove_if(
					restricted_tokens.begin(),
					restricted_tokens.end(),
					[](const std::string& s) { return s.empty(); }),
				restricted_tokens.end());

			if (restricted_tokens.empty()) {
				continue;
			}

			if (restricted_tokens.size() > filed_after_sid.size()) {
				continue;
			}

			bool matches = true;

			for (size_t k = 0; k < restricted_tokens.size(); ++k) {
				if (StripRouteTokenSuffixForValidation_(restricted_tokens[k]) != filed_after_sid[k]) {
					matches = false;
					break;
				}
			}

			if (matches) {
				LOG_TRACE("SidLevelRestrictionRouteMatches_: matched restricted route '{}'",
					item.GetString());
				return true;
			}
		}

		return false;
	}

	return false;
}

bool CVFPCPlugin::MatchingSidRestrictionHasTimeWindow_(
	const FlightPlanRow& row,
	const rapidjson::Value& restrictions) const
{
	if (!restrictions.IsArray()) {
		return false;
	}

	for (const auto& restriction : restrictions.GetArray()) {
		if (!restriction.IsObject()) {
			continue;
		}

		RestrictionFailureFlags fails{};

		if (!RestrictionObjectMatches_(row, restriction, fails)) {
			continue;
		}

		const auto* startObj = FindMemberValue(restriction, "start");
		const auto* endObj = FindMemberValue(restriction, "end");

		return startObj && endObj &&
			startObj->IsObject() &&
			endObj->IsObject();
	}

	return false;
}

static std::string FormatWindowAsUtc(const std::string& start, const std::string& end)
{
	auto toMinutes = [](const std::string& hhmm) -> int {
		return std::stoi(hhmm.substr(0, 2)) * 60 +
			std::stoi(hhmm.substr(2, 2));
		};

	auto fromMinutes = [](int mins) -> std::string {
		while (mins < 0) mins += 24 * 60;
		mins %= 24 * 60;

		const int h = mins / 60;
		const int m = mins % 60;

		return fmt::format("{:02}:{:02}", h, m);
		};

	// UK winter: local time is UTC.
	// UK summer/BST: local time is UTC+1.
	//
	// Temporary simple version:
	// Use current local offset from the system clock.
	const std::time_t now = std::time(nullptr);

	std::tm local_tm{};
	std::tm utc_tm{};

	localtime_s(&local_tm, &now);
	gmtime_s(&utc_tm, &now);

	const int local_minutes =
		local_tm.tm_hour * 60 + local_tm.tm_min;

	const int utc_minutes =
		utc_tm.tm_hour * 60 + utc_tm.tm_min;

	int offset = local_minutes - utc_minutes;

	if (offset > 12 * 60) offset -= 24 * 60;
	if (offset < -12 * 60) offset += 24 * 60;

	const int start_utc = toMinutes(start) - offset;
	const int end_utc = toMinutes(end) - offset;

	return fromMinutes(start_utc) + "-" + fromMinutes(end_utc);
}

std::string CVFPCPlugin::FormatRestrictionTimeWindow_(
	const rapidjson::Value& restriction) const
{
	const auto* startObj = FindMemberValue(restriction, "start");
	const auto* endObj = FindMemberValue(restriction, "end");

	if (!startObj || !endObj ||
		!startObj->IsObject() ||
		!endObj->IsObject()) {
		return {};
	}

	const auto* startTime = FindMemberValue(*startObj, "time");
	const auto* endTime = FindMemberValue(*endObj, "time");

	if (!startTime || !endTime ||
		!startTime->IsString() ||
		!endTime->IsString()) {
		return {};
	}

	std::string start = startTime->GetString();
	std::string end = endTime->GetString();

	if (start.size() != 4 || end.size() != 4) {
		return {};
	}

	const std::string local_window = start.substr(0, 2) + ":" + start.substr(2, 2) +
		"-" +
		end.substr(0, 2) + ":" + end.substr(2, 2) + " local";
	
	const std::string utc_window = FormatWindowAsUtc(start, end);

	if (utc_window.empty()) {
		return local_window;
	} 
	else {
		return local_window + " (" + utc_window + "z)";
	}
}

std::string CVFPCPlugin::MatchingSidRestrictionTimeWindowText_(
	const FlightPlanRow& row,
	const rapidjson::Value& restrictions) const
{
	if (!restrictions.IsArray()) {
		return {};
	}

	for (const auto& restriction : restrictions.GetArray()) {
		if (!restriction.IsObject()) {
			continue;
		}

		RestrictionFailureFlags fails{};

		if (!RestrictionObjectMatches_(row, restriction, fails)) {
			continue;
		}

		const std::string window = FormatRestrictionTimeWindow_(restriction);
		if (!window.empty()) {
			return window;
		}
	}

	return {};
}

std::string CVFPCPlugin::MatchingConstraintRestrictionTimeWindowText_(
	const FlightPlanRow& row,
	const rapidjson::Value& constraints,
	const std::vector<size_t>& successes,
	const std::vector<std::string>& normalised_route) const
{
	if (!constraints.IsArray() || successes.empty()) {
		return {};
	}

	for (size_t idx : successes) {
		if (idx >= constraints.Size()) {
			continue;
		}

		const auto& constraint =
			constraints[static_cast<rapidjson::SizeType>(idx)];

		if (!constraint.IsObject()) {
			continue;
		}

		const auto* restrictions = FindArrayMember(constraint, "restrictions");

		if (!restrictions || restrictions->Empty()) {
			continue;
		}

		const auto restriction_result =
			EvaluateConstraintRestrictions_(row, *restrictions);

		if (!restriction_result.passed) {
			continue;
		}

		const auto* routeArr = FindArrayMember(constraint, "route");

		if (!routeArr || routeArr->Empty()) {
			continue;
		}

		bool exact_route_match = false;

		for (const auto& routeVal : routeArr->GetArray()) {
			if (!routeVal.IsString()) {
				continue;
			}

			std::vector<std::string> expected = split(routeVal.GetString(), ' ');

			for (auto& token : expected) {
				to_upper(token);
			}

			if (expected.size() != normalised_route.size()) {
				continue;
			}

			bool same = true;

			for (size_t i = 0; i < expected.size(); ++i) {
				if (expected[i] != normalised_route[i]) {
					same = false;
					break;
				}
			}

			if (same) {
				exact_route_match = true;
				break;
			}
		}

		if (!exact_route_match) {
			continue;
		}

		for (const auto& restriction : restrictions->GetArray()) {
			if (!restriction.IsObject()) {
				continue;
			}

			const std::string window =
				FormatRestrictionTimeWindow_(restriction);

			if (!window.empty()) {
				return window;
			}
		}
	}

	return {};
}

//==============================================================
// 10. Validation output builders
//==============================================================
//Outputs route bans as string
std::string CVFPCPlugin::BansOutput(const rapidjson::Value& constraints,
	std::vector<size_t> successes,
	std::vector<std::string> extracted_route,
	std::string dest,
	int rfl) const
{
	std::vector<std::string> bans{};

	for (size_t each : successes) {
		if (each >= constraints.Size()) {
			continue;
		}

		const auto& constraint = constraints
			[static_cast<rapidjson::SizeType>(each)];
		if (!constraint.IsObject()) {
			continue;
		}

		const auto* alertsArr = FindArrayMember(constraint, "alerts");
		if (!alertsArr || alertsArr->Empty()) {
			continue;
		}

		for (rapidjson::SizeType i = 0; i < alertsArr->Size(); ++i) {
			const auto& alert = (*alertsArr)[i];
			if (!alert.IsObject()) {
				continue;
			}

			const auto* banVal = FindMemberValue(alert, "ban");
			if (!banVal || !banVal->IsBool() || !banVal->GetBool()) {
				continue;
			}

			const auto* srdVal = FindMemberValue(alert, "srd");
			if (srdVal && srdVal->IsInt()) {
				bans.push_back("SRD Note " + to_string(srdVal->GetInt
				()));
			}

			const auto* noteVal = FindMemberValue(alert, "note");
			if (noteVal && noteVal->IsString()) {
				bans.push_back(noteVal->GetString());
			}
			else {
				bans.push_back("Alternative Route: " +
					RouteOutput(constraints, extracted_route, dest,
						rfl, true));
			}
		}
	}

	sort(bans.begin(), bans.end());
	auto itr = unique(bans.begin(), bans.end());
	bans.erase(itr, bans.end());
	string out;

	for (const string& each : bans) {
		out += each + RESULT_SEP;
	}

	if (out.empty()) {
		out = NO_RESULTS;
	}
	else {
		out.erase(out.size() - RESULT_SEP.size());
	}
	return "Route Banned: " + out + ".";
}

//Outputs route warnings as string
std::string CVFPCPlugin::WarningsOutput(const rapidjson::Value& constraints,
	std::vector<size_t> successes,
	std::vector<std::string> extracted_route,
	std::string dest,
	int rfl) const
{
	std::vector<std::string> warnings{};

	for (size_t each : successes) {
		if (each >= constraints.Size()) {
			continue;
		}

		const auto& constraint = constraints
			[static_cast<rapidjson::SizeType>(each)];
		if (!constraint.IsObject()) {
			continue;
		}

		const auto* alertsArr = FindArrayMember(constraint, "alerts");
		if (!alertsArr || alertsArr->Empty()) {
			continue;
		}

		for (size_t i = 0; i < alertsArr->Size(); i++) {

			const auto& alert = (*alertsArr)[i];
			if (!alert.IsObject()) {
				continue;
			}

			const auto* warnVal = FindMemberValue(alert, "warn");
			if (!warnVal || !warnVal->IsBool() || !warnVal->
				GetBool()) {
				continue;
			}

			const auto* srdVal = FindMemberValue(alert, "srd");
			if (srdVal && srdVal->IsInt()) {
				warnings.push_back("SRD Note " + to_string(srdVal->GetInt()));
			}

			const auto* noteVal = FindMemberValue(alert, "note");
			if (noteVal && noteVal->IsString()) {
				warnings.push_back(noteVal->GetString());
			}
			else {
				warnings.push_back("Alternative Route: " +
					RouteOutput(constraints, extracted_route, dest,
						rfl, true));
			}
		}
	}

	std::sort(warnings.begin(), warnings.end());
	vector<string>::iterator itr = unique(warnings.begin(), warnings.end());
	warnings.erase(itr, warnings.end());
	string out = "";

	for (string each : warnings) {
		out += each + RESULT_SEP;
	}

	if (out == "") {
		out = NO_RESULTS;
	}
	else {
		out = out.substr(0, out.length() - 2);
	}

	return "Warnings: " + out + ".";
}

std::string CVFPCPlugin::AlternativesOutput(const rapidjson::Value& sid_ele,
	std::vector<size_t> successes)const
{
	vector<string> alts{};

	const auto* sidRestrictions = FindArrayMember(sid_ele, "restrictions");
	if (sidRestrictions) {
		vector<string> temp = AlternativesSingle(*sidRestrictions);
		alts.insert(alts.end(), temp.begin(), temp.end());
	}

	const auto* constraints = FindArrayMember(sid_ele, "constraints");
	if (constraints) {
		for (size_t each : successes) {
			if (each >= constraints->Size()) {
				continue;
			}
			const auto& constraint = (*constraints)
				[static_cast<rapidjson::SizeType>(each)];
			if (!constraint.IsObject()) {
				continue;
			}
			const auto* restrictionArr = FindArrayMember(constraint, "restrictions");
			if (!restrictionArr) {
				continue;
			}
			std::vector<std::string> temp = AlternativesSingle(*restrictionArr);
			alts.insert(alts.end(), temp.begin(), temp.end());
		}
	}

	std::sort(alts.begin(), alts.end());
	std::vector<std::string>::iterator itr = unique(alts.begin(), alts.end());
	alts.erase(itr, alts.end());

	if (alts.empty()) {
		return "Recommended Alternatives: " + std::string(NO_RESULTS) +
			".";
	}

	std::string out = "Recommended Alternatives: ";
	for (const std::string& each : alts) {
		out += each + RESULT_SEP;
	}

	out.erase(out.size() - RESULT_SEP.size());
	out += ".";
	return out;
}

std::vector<std::string> CVFPCPlugin::AlternativesSingle(const rapidjson::Value& restrictions)const
{
	std::vector<std::string> alts{};

	if (!restrictions.IsArray() || restrictions.Empty()) {
		return alts;
	}

	for (rapidjson::SizeType i = 0; i < restrictions.Size(); ++i) {
		const auto& restriction = restrictions[i];
		if (!restriction.IsObject()) {
			continue;
		}

		const auto* altArr = FindArrayMember(restriction, "alt");
		if (!altArr || altArr->Empty()) {
			continue;
		}

		for (rapidjson::SizeType j = 0; j < altArr->Size(); ++j) {
			const auto& alt = (*altArr)[j];
			if (alt.IsString()) {
				alts.push_back(alt.GetString());
			}
		}
	}
	return alts;
}

//Outputs aircraft type and date/time restrictions (from Restrictions array) as string
std::string CVFPCPlugin::RestrictionsOutput(const rapidjson::Value& sid_ele,
	const FlightPlanRow& row,
	const bool check_type,
	const bool check_time,
	const bool check_ban,
	const std::vector<size_t> successes) const
{
	std::vector<std::vector<std::string>> rests{};

	const std::string sid_label =
		row.sid.empty()
		? "SID Restrictions"
		: fmt::format("SID Restrictions for {}", row.sid);

	if (const auto* sidRestrictions = FindArrayMember(sid_ele, "restrictions")) {
		auto temp = RestrictionsSingle(*sidRestrictions, row, check_type, check_time, check_ban);
		rests.insert(rests.end(), temp.begin(), temp.end());
	}

	if (const auto* constraints = FindArrayMember(sid_ele, "constraints")) {
		for (size_t each : successes) {
			if (each >= constraints->Size()) continue;

			const auto& constraint = (*constraints)[static_cast<rapidjson::SizeType>(each)];
			if (!constraint.IsObject()) continue;

			if (const auto* restrictionArr = FindArrayMember(constraint, "restrictions")) {
				auto temp = RestrictionsSingle(*restrictionArr, row, check_type, check_time, check_ban);
				rests.insert(rests.end(), temp.begin(), temp.end());
			}
		}
	}

	sort(rests.begin(), rests.end());
	auto itr = unique(rests.begin(), rests.end());
	rests.erase(itr, rests.end());

	// If we have both:
	//   "A21N is not permitted on this SID"
	// and:
	//   "Use GOSAM instead because A21N is not permitted on this SID"
	// keep only the more useful alternative-routing message.
	if (check_type && !row.aircraft_type.empty()) {
		const std::string generic_type_failure =
			row.aircraft_type + " is not permitted on this SID";

		const bool has_better_alt_message =
			std::any_of(rests.begin(), rests.end(),
				[&](const std::vector<std::string>& r) {
					return !r.empty()
						&& r[0].find("Use ") != std::string::npos
						&& r[0].find(" because " + generic_type_failure) != std::string::npos;
				});

		if (has_better_alt_message) {
			rests.erase(
				std::remove_if(rests.begin(), rests.end(),
					[&](const std::vector<std::string>& r) {
						return !r.empty() && r[0] == generic_type_failure;
					}),
				rests.end());
		}
	}

	std::string out;

	for (size_t i = 0; i < rests.size(); ++i) {
		std::string temp;

		if (check_ban && !rests[i][2].empty()) {
			temp += rests[i][2];
		}

		if (check_type && !rests[i][0].empty()) {
			if (!temp.empty()) temp += " for ";
			temp += rests[i][0];
		}

		if (check_time && !rests[i][1].empty()) {
			if (!temp.empty()) {
				temp += " between ";
				temp += rests[i][1];
			}
			else {
				temp += "This route is only permitted ";
				temp += rests[i][1];
			}
		}

		if (!temp.empty()) {
			out += temp + RESULT_SEP;
		}
	}

	if (out.empty()) {
		if (check_ban) {
			return sid_label + ": Route is not permitted by restriction.";
		}

		if (check_type) {
			if (!row.aircraft_type.empty()) {
				return fmt::format(
					"{}: {} is not permitted on this SID.",
					sid_label,
					row.aircraft_type);
			}

			return fmt::format(
				"{}: Aircraft type is not permitted on this SID.",
				sid_label);
		}

		if (check_time) {
			return fmt::format(
				"{}: Filed EOBT is outside the permitted time window.",
				sid_label);
		}

		return fmt::format(
			"{}: Restriction not satisfied.",
			sid_label);
	}

	out.erase(out.size() - RESULT_SEP.size());
	return sid_label + ": " + out + ".";
}

std::vector<std::vector<std::string>> CVFPCPlugin::RestrictionsSingle(
	const rapidjson::Value& restrictions,
	const FlightPlanRow& row,
	bool check_type,
	bool check_time,
	bool check_ban) const
{
	std::vector<std::vector<std::string>> rests{};

	if (!restrictions.IsArray() || restrictions.Empty()) {
		return rests;
	}

	std::string fallback_time_window;
	std::string fallback_alt_text;

	for (rapidjson::SizeType i = 0; i < restrictions.Size(); ++i) {
		const auto& r = restrictions[i];

		if (!r.IsObject()) {
			continue;
		}

		if (fallback_time_window.empty()) {
			fallback_time_window = FormatRestrictionTimeWindow_(r);
		}

		if (fallback_alt_text.empty()) {
			if (const auto* altArr = FindArrayMember(r, "alt");
				altArr && !altArr->Empty()) {

				for (rapidjson::SizeType j = 0; j < altArr->Size(); ++j) {
					if (!(*altArr)[j].IsString()) {
						continue;
					}

					if (!fallback_alt_text.empty()) {
						fallback_alt_text += RESULT_SEP;
					}

					fallback_alt_text += (*altArr)[j].GetString();
				}
			}
		}

		if (!fallback_time_window.empty() && !fallback_alt_text.empty()) {
			break;
		}
	}

	for (rapidjson::SizeType i = 0; i < restrictions.Size(); ++i) {
		const auto& restriction = restrictions[i];
		if (!restriction.IsObject()) {
			continue;
		}

		std::vector<std::string> this_rest{ "", "", "" };

		if (check_type) {
			if (const auto* typesArr = FindArrayMember(restriction, "types")) {
				const bool type_matches =
					RestrictionTypeSelectorMatches_(*typesArr, row);

				// Only report a type failure when this restriction is genuinely
				// a type exclusion. If the type does not match but this restriction
				// is only carrying alternative-route text, do not report it as:
				// "A321 is not permitted on this SID".
				if (!type_matches) {
					const bool has_time_window =
						!FormatRestrictionTimeWindow_(restriction).empty();

					if (!has_time_window) {
						continue;
					}
				}

				if (!type_matches) {
					std::string altText;

					if (const auto* altArr = FindArrayMember(restriction, "alt");
						altArr && !altArr->Empty()) {

						for (rapidjson::SizeType j = 0; j < altArr->Size(); ++j) {
							if ((*altArr)[j].IsString()) {
								if (!altText.empty()) {
									altText += RESULT_SEP;
								}
								altText += (*altArr)[j].GetString();
							}
						}
					}

					if (!altText.empty()) {
						this_rest[0] = fmt::format(
							"Use {} instead because {} is not permitted on this SID",
							altText,
							row.aircraft_type);
					}
					else {
						this_rest[0] = fmt::format(
							"{} is not permitted on this SID",
							row.aircraft_type);
					}
				}
			}
		}

		// If the failure is time-based and an alternative exists,
		// do not say the aircraft type is invalid.
		// The type is only identifying which aircraft the time rule applies to.
		if (check_time) {
			std::string altText;

			if (const auto* altArr = FindArrayMember(restriction, "alt");
				altArr && !altArr->Empty()) {

				for (rapidjson::SizeType j = 0; j < altArr->Size(); ++j) {
					if (!(*altArr)[j].IsString()) {
						continue;
					}

					if (!altText.empty()) {
						altText += RESULT_SEP;
					}

					altText += (*altArr)[j].GetString();
				}
			}

			if (altText.empty()) {
				altText = fallback_alt_text;
			}

			std::string window = FormatRestrictionTimeWindow_(restriction);

			if (window.empty()) {
				window = fallback_time_window;
			}

			if (!altText.empty()) {
				this_rest[0] = fmt::format(
					"Use {} instead because {} on this SID is only permitted {}",
					altText,
					row.aircraft_type.empty() ? "this aircraft type" : row.aircraft_type,
					window);
			}
			else if (!window.empty()) {
				this_rest[1] = window;
			}
		}
		else if (check_type) {
			std::string altText;

			if (const auto* altArr = FindArrayMember(restriction, "alt");
				altArr && !altArr->Empty()) {

				for (rapidjson::SizeType j = 0; j < altArr->Size(); ++j) {
					if (!(*altArr)[j].IsString()) {
						continue;
					}

					if (!altText.empty()) {
						altText += RESULT_SEP;
					}

					altText += (*altArr)[j].GetString();
				}
			}

			if (!altText.empty()) {
				this_rest[0] = fmt::format(
					"Use {} instead because {} is not permitted on this SID",
					altText,
					row.aircraft_type);
			}
			else {
				this_rest[0] = fmt::format(
					"{} is not permitted on this SID",
					row.aircraft_type);
			}
		}

		if (check_ban) {
			this_rest[2] = "Not permitted";
		}

		if (!this_rest[0].empty() || !this_rest[1].empty() || !this_rest[2].empty()) {
			rests.push_back(this_rest);
		}
	}

	return rests;
}

//Outputs valid suffices (from Restrictions array) as string
std::string CVFPCPlugin::SuffixOutput(const rapidjson::Value& sid_ele, const std::vector<size_t> successes) const
{
	std::vector<std::string> suffices{};
	// SID-level restrictions
	if (const auto* sidRestrictions = FindArrayMember(sid_ele, "restrictions")) {
		std::vector<std::string> temp = SuffixSingle(*sidRestrictions);
		suffices.insert(suffices.end(), temp.begin(), temp.end());
	}

	// Constraint-level restrictions
	if (const auto* constraints = FindArrayMember(sid_ele, "constraints")) {
		for (size_t each : successes) {
			if (each >= constraints->Size()) {
				continue;
			}

			const auto& constraint = (*constraints)
				[static_cast<rapidjson::SizeType>(each)];
			if (!constraint.IsObject()) {
				continue;
			}

			if (const auto* restrictionArr = FindArrayMember(constraint, "restrictions")) {
				std::vector<std::string> temp = SuffixSingle(*restrictionArr);
				suffices.insert(suffices.end(), temp.begin(), temp.end());
			}
		}
	}

	sort(suffices.begin(), suffices.end());
	auto itr = unique(suffices.begin(), suffices.end());
	suffices.erase(itr, suffices.end());
	std::string out = "Suffix. Valid Suffices: ";

	if (suffices.empty()) {
		out += "Any.";
	}
	else {
		for (const std::string& each : suffices) {
			out += each + RESULT_SEP;
		}
		out.erase(out.size() - RESULT_SEP.size());
		out += ".";
	}
	return out;
}

std::vector<std::string> CVFPCPlugin::SuffixSingle(const rapidjson::Value& restrictions) const
{
	std::vector<std::string> suffices{};

	if (!restrictions.IsArray() || restrictions.Empty()) {
		return suffices;
	}

	for (rapidjson::SizeType i = 0; i < restrictions.Size(); ++i) {
		const auto& restriction = restrictions[i];
		if (!restriction.IsObject()) {
			continue;
		}

		const auto* suffixArr = FindArrayMember(restriction, "suffix");
		if (!suffixArr || suffixArr->Empty()) {
			continue;
		}

		bool banned = false;
		if (const auto* bannedValue = FindMemberValue(restriction, "banned");
			bannedValue && bannedValue->IsBool()) {
			banned = bannedValue->GetBool();
		}

		for (rapidjson::SizeType j = 0; j < suffixArr->Size(); ++j) {
			const auto& suffix = (*suffixArr)[j];
			if (!suffix.IsString()) {
				continue;
			}

			std::string out;
			if (banned) {
				out += "Not ";
			}
			out += suffix.GetString();
			suffices.push_back(out);
		}
	}
	return suffices;
}

//Outputs valid cruise level direction (from Constraints array) as string
std::string CVFPCPlugin::DirectionOutput(const rapidjson::Value& constraints,
	std::vector<size_t> successes)const
{
	bool lvls[2]{ false, false };

	for (size_t each : successes) {
		if (each >= constraints.Size()) {
			continue;
		}

		const auto& constraint = constraints[static_cast<rapidjson::SizeType>(each)];
		const auto* dirVal = FindMemberValue(constraint, "dir");
		if (dirVal && dirVal->IsString()) {
			std::string val = dirVal->GetString();
			if (val == EVEN_DIRECTION) {
				lvls[0] = true;
			}
			else if (val == ODD_DIRECTION) {
				lvls[1] = true;
			}
		}
		else {
			lvls[0] = true;
			lvls[1] = true;
		}
	}

	std::string out = "Odd-Even Rule. Required: ";
	if (lvls[0] && lvls[1]) {
		out += "Any";
	}
	else if (lvls[0]) {
		out += "Even";
	}
	else if (lvls[1]) {
		out += "Odd";
	}
	else {
		out += "Any";
	}
	return out;
}

//Outputs valid cruise level blocks (from Constraints array) as string
std::string CVFPCPlugin::MinMaxOutput(const rapidjson::Value& constraints,
	std::vector<size_t> successes)const
{
	std::vector<std::vector<int>> raw_lvls{};

	for (size_t each : successes) {

		if (each >= constraints.Size()) {
			continue;
		}

		std::vector<int> lvls = { MININT, MAXINT };

		const auto& constraint = constraints[static_cast<rapidjson::SizeType>(each)];
		const auto* minVal = FindMemberValue(constraint, "min");
		if (minVal && minVal->IsInt()) {
			lvls[0] = minVal->GetInt();
		}

		const auto* maxVal = FindMemberValue(constraint, "max");
		if (maxVal && maxVal->IsInt()) {
			lvls[1] = maxVal->GetInt();
		}

		raw_lvls.push_back(lvls);
	}

	if (raw_lvls.empty()) {
		return "Min/Max Level" + string(NO_RESULTS) + ".";
	}

	size_t i = 0;
	while (i < raw_lvls.size() - 1) {
		bool changed = false;
		for (size_t j = 0; j < raw_lvls.size(); j++) {
			if (i == j) continue;
			//Item j is a subset of Item i
			if (raw_lvls[j][0] >= raw_lvls[i][0] && raw_lvls[j][1] <=
				raw_lvls[i][1]) {
				raw_lvls.erase(raw_lvls.begin() + j);
				changed = true;
				break;
			}
			//Item j extends higher than Item i
			else if (raw_lvls[j][0] >= raw_lvls[i][0]) {
				raw_lvls[i][1] = raw_lvls[j][1];
				raw_lvls.erase(raw_lvls.begin() + j);
				changed = true;
				break;
			}
			//Item j extends lower than Item i
			else if (raw_lvls[j][1] <= raw_lvls[i][1]) {
				raw_lvls[i][0] = raw_lvls[j][0];
				raw_lvls.erase(raw_lvls.begin() + j);
				changed = true;
				break;
			}
		}

		if (!changed) {
			i++;
		}
	}

	std::string out = "Min/Max Level: ";
	for (std::vector<int> each : raw_lvls) {
		if (each[0] == MININT && each[1] == MAXINT) {
			out += "Any Level, ";
		}
		else if (each[0] == MININT) {
			out += std::to_string(each[1]) + "-, ";
		}
		else if (each[1] == MAXINT) {
			out += std::to_string(each[0]) + "+, ";
		}
		else {
			out += std::to_string(each[0]) + "-" + std::to_string(each[1]);
			out += RESULT_SEP;
		}
	}

	out = out.substr(0, out.size() - 2) + ".";
	return out;
}

//Outputs more detail for a Min/Max failure to make it more user friendly.
std::string CVFPCPlugin::LevelFailureDetail_(
	const rapidjson::Value& constraints,
	const std::vector<size_t>& candidates,
	const FlightPlanRow& row) const
{
	if (candidates.empty()) {
		return "Filed FL" + std::to_string(row.rfl / 100) +
			" is outside the permitted level range.";
	}

	const auto& c = constraints[static_cast<rapidjson::SizeType>(candidates.front())];

	int min = 0;
	int max = 0;

	if (const auto* v = FindMemberValue(c, "min"); v && v->IsInt()) {
		min = v->GetInt();
	}

	if (const auto* v = FindMemberValue(c, "max"); v && v->IsInt()) {
		max = v->GetInt();
	}

	std::string reason;

	if (const auto* alerts = FindArrayMember(c, "alerts"); alerts && !alerts->Empty()) {
		for (const auto& alert : alerts->GetArray()) {
			if (!alert.IsObject()) {
				continue;
			}

			const auto* note = FindMemberValue(alert, "note");
			if (note && note->IsString() && std::strlen(note->GetString()) > 0) {
				reason = note->GetString();
			}

			const auto* srd = FindMemberValue(alert, "srd");
			if (srd && srd->IsInt()) {
				if (!reason.empty()) {
					reason += " ";
				}
				reason += "SRD Note " + std::to_string(srd->GetInt()) + ".";
			}

			break;
		}
	}

	std::string text = "Filed FL" + std::to_string(row.rfl / 100);

	if (max > 0 && (row.rfl / 100) > max) {
		text += " exceeds maximum permitted FL" + std::to_string(max);
	}
	else if (min > 0 && (row.rfl / 100) < min) {
		text += " is below minimum permitted FL" + std::to_string(min);
	}
	else {
		text += " is outside the permitted level range";
	}

	text += " for " + row.origin + "->" + row.destination;

	if (!reason.empty()) {
		text += " (" + reason + ")";
	}

	text += ".";

	return text;
}

//Outputs valid initial routes (from Constraints array) as string
std::string CVFPCPlugin::RouteOutput(const rapidjson::Value& constraints,
	const std::vector<std::string>&
	extracted_route,
	const std::string& dest,
	int rfl,
	bool req_lvl) const
{
	std::vector<size_t> pos;
	pos.reserve(constraints.Size());

	for (size_t i = 0; i < constraints.Size(); ++i) {
		pos.push_back(i);
	}

	bool found_level_match = false;

	auto apply_filter = [&](auto predicate) {
		std::vector<size_t> next;
		next.reserve(pos.size());

		for (size_t idx : pos) {
			if (predicate(constraints[idx])) {
				next.push_back(idx);
			}
		}

		if (!next.empty()) {
			pos = std::move(next);
			return true;
		}

		return false;
		};

	// 0. exact dest match, but only for records that don't depend on points / nopoints
	if (apply_filter([&](const rapidjson::Value& c) {
		bool res = false;
		if (const auto* dests = FindArrayMember(c, "dests")) {
			for (const auto& d : dests->GetArray()) {
				if (d.IsString() && dest == d.GetString()) {
					res = true;
					break;
				}
			}
		}

		if (const auto* nodests = FindArrayMember(c, "nodests")) {
			for (const auto& nd : nodests->GetArray()) {
				if (nd.IsString() && startsWith(nd.GetString(),
					dest.c_str())) {
					res = false;
					break;
				}
			}
		}

		if (FindArrayMember(c, "points") || FindArrayMember(c, "nopoints")) {
			res = false;
		}
		return res;
		}))
	{
		// same behaviour as your original code: skip to stage 4 next
	}
	else {
		apply_filter([&](const rapidjson::Value& c) {
			const auto* dests = FindArrayMember(c, "dests");
			if (!dests) return true;
			return ArrayContainsStringPrefixMatch(*dests, dest);
			});
		apply_filter([&](const rapidjson::Value& c) {
			const auto* nodests = FindArrayMember(c, "nodests");
			if (!nodests) return true;
			return !ArrayContainsStringPrefixMatch(*nodests, dest);
			});
		apply_filter([&](const rapidjson::Value& c) {
			const auto* points = FindArrayMember(c, "points");
			if (!points) return true;
			return RouteContainsAnyPoint_(*points, extracted_route);
			});
	}
	apply_filter([&](const rapidjson::Value& c) {
		const auto* nopoints = FindArrayMember(c, "nopoints");
		if (!nopoints) return true;
		return !RouteContainsAnyPoint_(*nopoints, extracted_route);
		});
	apply_filter([&](const rapidjson::Value& c) {
		bool res = true;
		const int fl = rfl / 100;
		int minlvl = 0;
		if (GetIntMember(c, "min", minlvl) && minlvl > fl) {
			res = false;
		}
		int maxlvl = 0;
		if (GetIntMember(c, "max", maxlvl) && maxlvl < fl) {
			res = false;
		}
		if (res) {
			found_level_match = true;
		}
		return res;
		});
	apply_filter([&](const rapidjson::Value& c) {
		const auto* alerts = FindArrayMember(c, "alerts");
		if (!alerts) return true;
		for (const auto& alert : alerts->GetArray()) {
			if (!alert.IsObject()) continue;
			auto it = alert.FindMember("ban");
			if (it != alert.MemberEnd() &&
				it->value.IsBool() &&
				it->value.GetBool()) {
				return false;
			}
		}
		return true;
		});
	std::vector<std::string> out;

	for (size_t idx : pos) {
		const rapidjson::Value& c = constraints[idx];

		std::string positem;
		std::string route_text = JoinStringArray(FindArrayMember(c, "route"), RESULT_SEP);

		if (!route_text.empty()) {
			positem += route_text;
		}

		std::string points_text = JoinStringArray(FindArrayMember(c, "points"), RESULT_SEP);
		if (!points_text.empty()) {
			if (!positem.empty()) {
				positem += " and ";
			}
			positem += "via " + points_text;
		}

		std::string negitem;
		std::string noroute_text = JoinStringArray(FindArrayMember(c, "noroute"), RESULT_SEP);
		std::string nopoints_text = JoinStringArray(FindArrayMember(c, "nopoints"), RESULT_SEP);

		if (!noroute_text.empty()) {
			negitem += noroute_text;
		}

		if (!nopoints_text.empty()) {
			if (!negitem.empty()) {
				negitem += " or ";
			}
			negitem += "via " + nopoints_text;
		}

		if (!negitem.empty()) {
			negitem = "not " + negitem;
		}

		int minlvl = MININT;
		int maxlvl = MAXINT;
		GetIntMember(c, "min", minlvl);
		GetIntMember(c, "max", maxlvl);
		std::string lvlitem;

		if (minlvl == MININT && maxlvl == MAXINT) {
			lvlitem = "Any Level";
		}
		else if (minlvl == MININT) {
			lvlitem = std::to_string(maxlvl) + "-";
		}
		else if (maxlvl == MAXINT) {
			lvlitem = std::to_string(minlvl) + "+";
		}
		else {
			lvlitem = std::to_string(minlvl) + "-" + std::to_string
			(maxlvl);
		}
		std::string item = positem;
		if (!negitem.empty()) {
			if (!item.empty()) item += " but ";
			item += negitem;
		}
		item += " (" + lvlitem + ")";
		out.push_back(std::move(item));
	}

	std::string outstring;
	if (pos.empty() || (req_lvl && !found_level_match)) {
		outstring = NO_RESULTS;
	}
	else {
		for (size_t i = 0; i < out.size(); ++i) {
			if (i > 0) outstring += " / ";
			outstring += out[i];
		}
	}
	return "Valid Initial Routes: " + outstring + ".";
}


// ADR-004 reporting only: use the actual exit-check flags, and re-use both
// existing filters when assessing advice. No airport snapshot is modified.
std::vector<CVFPCPlugin::ExitPointDiagnostic> CVFPCPlugin::BuildExitPointDiagnostics_(
	const rapidjson::Value& airport, const FlightPlanRow& row,
	const rapidjson::Value& constraints, const std::vector<bool>& exit_validity) const
{
	std::vector<ExitPointDiagnostic> diagnostics;
	const auto* sids = FindArrayMember(airport, "sids");
	if (!sids) return diagnostics;
	const bool passed = std::any_of(exit_validity.begin(), exit_validity.end(), [](bool v) { return v; });
	const std::string departure = row.sid.empty() ? "non-SID" : StripRouteTokenSuffixForValidation_(row.first_waypoint);

	// Only points named by airport exit constraints are known exits. Do not
	// guess that the last extracted waypoint (often the destination) is an exit.
	std::vector<std::string> known;
	for (const auto& sid : sids->GetArray()) {
		const auto* conditions = FindArrayMember(sid, "constraints");
		if (!conditions) continue;
		for (const auto& condition : conditions->GetArray()) {
			for (const char* key : { "points", "nopoints" }) {
				if (const auto* points = FindArrayMember(condition, key)) {
					for (const auto& point : points->GetArray()) {
						if (point.IsString()) known.emplace_back(point.GetString());
					}
				}
			}
		}
	}

	// A negative-only rule can permit an already known exit, but cannot identify
	// an arbitrary extracted waypoint as an exit in the absence of positive data.
	auto supports_point = [&](const rapidjson::Value& condition, const std::string& point) {
		const auto* positive = FindArrayMember(condition, "points");
		const auto* negative = FindArrayMember(condition, "nopoints");
		const bool has_exit_rule = (positive && !positive->Empty()) || (negative && !negative->Empty());
		return has_exit_rule && (!positive || positive->Empty() || arrayContainsString(*positive, point)) &&
			(!negative || !arrayContainsString(*negative, point));
	};
	std::vector<std::string> seen;
	for (const auto& point : row.extracted_points) {
		if (std::find(known.begin(), known.end(), point) == known.end() ||
			std::find(seen.begin(), seen.end(), point) != seen.end()) continue;
		seen.push_back(point);
		if (passed) {
			bool permitted = false;
			for (size_t i = 0; i < exit_validity.size() && i < constraints.Size(); ++i) {
				if (exit_validity[i] && supports_point(constraints[static_cast<rapidjson::SizeType>(i)], point)) {
					permitted = true;
					break;
				}
			}
			if (!permitted) continue;
			const bool explicitly_filed = std::any_of(row.route_points.begin(), row.route_points.end(), [&](const std::string& token) {
				return StripRouteTokenSuffixForValidation_(to_upper(token)) == point;
			});
			if (explicitly_filed) continue;
			diagnostics.push_back({ point, point + " absent from filed route",
				point + " is a permitted exit point for the filed departure and appears in EuroScope's extracted waypoint list, but is not explicitly included in the filed route." });
		}
		else {
			std::vector<std::string> alternatives;
			for (const auto& sid : sids->GetArray()) {
				const auto* name = FindMemberValue(sid, "point");
				const auto* conditions = FindArrayMember(sid, "constraints");
				if (!name || !name->IsString() || !conditions || conditions->Empty() ||
					std::string(name->GetString()) == departure) continue;
				std::vector<bool> candidates(conditions->Size(), true);
				candidates = checkDestination(*conditions, row.destination, candidates);
				candidates = checkExitPoint(*conditions, row.extracted_points, candidates);
				for (rapidjson::SizeType i = 0; i < conditions->Size(); ++i) {
					if (candidates[i] && supports_point((*conditions)[i], point)) {
						const std::string alternative = std::string(name->GetString()).empty() ? "non-SID" : name->GetString();
						if (std::find(alternatives.begin(), alternatives.end(), alternative) == alternatives.end()) {
							alternatives.push_back(alternative);
						}
						break;
					}
				}
			}
			// Retain configured departure order while removing duplicates above.
			std::string full = point + " is not a permitted exit point for the filed " + departure + " departure.";
			if (!alternatives.empty()) {
				full += " " + point + " is permitted via ";
				for (size_t i = 0; i < alternatives.size(); ++i) {
					if (i) full += i + 1 == alternatives.size() ? " or " : ", ";
					full += alternatives[i];
				}
				full += alternatives.size() == 1 ? " departure." : " departures.";
			}
			diagnostics.push_back({ point, point + " not permitted via " + departure, full });
		}
	}
	if (!passed && diagnostics.empty()) {
		diagnostics.push_back({ "", "No known exit point identified",
			"No known exit point was identified in EuroScope's extracted waypoint list for the filed " + departure + " departure. Exit-point validation failed." });
	}
	for (const auto& diagnostic : diagnostics) {
		LOG_DEBUG("Exit point diagnostic: callsign='{}' departure='{}' exit='{}' outcome='{}' reason='{}' filed_route='{}' extracted_points='{}'",
			row.callsign, departure, diagnostic.point, passed ? "warning" : "failure", diagnostic.summary,
			fmt::format("{}", fmt::join(row.route_points, " ")), fmt::format("{}", fmt::join(row.extracted_points, " ")));
	}
	return diagnostics;
}

//Outputs valid FIR exit points (from Constraints array) as string
std::string CVFPCPlugin::ExitPointOutput(const rapidjson::Value& airport,
	std::vector<std::string> points) const
{
	std::map<std::string, std::vector<std::string>> explicit_sids; // key = exit point
	std::vector<bool> implicit_sids;

	if (!airport.IsObject()) {
		return "Exit Point. Not Found.";
	}

	const auto* sids = FindArrayMember(airport, "sids");
	if (!sids || sids->Empty()) {
		return "Exit Point. Not Found.";
	}

	implicit_sids.assign(sids->Size(), false);
	for (rapidjson::SizeType i = 0; i < sids->Size(); ++i) {
		const auto& sid = (*sids)[i];
		if (!sid.IsObject()) {
			continue;
		}

		const auto* pointValue = FindMemberValue(sid, "point");
		if (!pointValue || !pointValue->IsString()) {
			continue;
		}

		const std::string sid_name = pointValue->GetString();
		const auto* conditions = FindArrayMember(sid, "constraints");
		if (!conditions) {
			continue;
		}

		for (rapidjson::SizeType j = 0; j < conditions->Size(); ++j) {
			const auto& condition = (*conditions)[j];
			if (!condition.IsObject()) {
				continue;
			}

			if (const auto* pointsArr = FindArrayMember(condition,
				"points")) {
				if (!pointsArr->Empty()) {
					for (const std::string& each : points) {
						if (arrayContainsString(*pointsArr, each)) {
							explicit_sids[each].push_back(sid_name);
						}
					}
					continue;
				}
			}

			if (const auto* noPointsArr = FindArrayMember(condition, "nopoints")) {
				if (!noPointsArr->Empty()) {
					implicit_sids[i] = true;
					for (const std::string& each : points) {
						if (arrayContainsString(*noPointsArr, each)) {
							implicit_sids[i] = false;
							break;
						}
					}
				}
			}
		}
	}

	std::vector<std::string> out;

	if (!explicit_sids.empty()) {
		for (auto& [exit_point, sid_list] : explicit_sids) {

			std::sort(sid_list.begin(), sid_list.end());
			sid_list.erase(std::unique(sid_list.begin(), sid_list.end()), sid_list.end());
			std::string single;

			for (const std::string& each : sid_list) {
				single += each.empty() ? "No SID" : each;
				single += RESULT_SEP;
			}

			if (!single.empty()) {
				single.erase(single.size() - RESULT_SEP.size());
			}
			else {
				single = "None";
			}
			out.push_back(exit_point + " is valid for: " + single);
		}
	}
	if (!std::all_of(implicit_sids.begin(), implicit_sids.end(), [](bool v) { return !v; })) {

		std::string single;

		for (rapidjson::SizeType i = 0; i < sids->Size(); ++i) {
			if (!implicit_sids[i]) {
				continue;
			}

			const auto& sid = (*sids)[i];
			const auto* pointValue = FindMemberValue(sid, "point");

			if (!pointValue || !pointValue->IsString()) {
				continue;
			}

			const std::string temp = pointValue->GetString();
			single += temp.empty() ? "No SID" : temp;
			single += RESULT_SEP;
		}

		if (!single.empty()) {
			single.erase(single.size() - RESULT_SEP.size());
		}
		else {
			single = "None";
		}

		std::string prefix;

		if (!out.empty()) {
			prefix = "Additionally, the following SIDs may perhaps be valid: ";
		}
		else {
			prefix = "The following SIDs may perhaps be valid: ";
		}

		out.push_back(prefix + single);
	}
	if (out.empty()) {
		return "Exit Point. Not Found.";
	}

	std::string outstring;
	for (const std::string& each : out) {
		outstring += each + ". ";
	}

	if (!outstring.empty()) {
		outstring.pop_back(); // trailing space
	}

	return "Exit Point. " + outstring;
}

//Outputs valid destinations (from Constraints array) as string
string CVFPCPlugin::DestinationOutput(const rapidjson::Value& airport,
	const string& dest) const
{
	std::vector<std::string> explicit_sids;
	std::vector<std::string> implicit_sids;

	if (!airport.IsObject()) {
		return "Destination. Not Found.";
	}

	const auto* sids = FindArrayMember(airport, "sids");
	if (!sids || sids->Empty()) {
		return "Destination. Not Found.";
	}

	for (rapidjson::SizeType i = 0; i < sids->Size(); ++i) {
		const auto& sid = (*sids)[i];
		if (!sid.IsObject()) {
			continue;
		}

		const auto* pointValue = FindMemberValue(sid, "point");
		if (!pointValue || !pointValue->IsString()) {
			continue;
		}

		const auto* conditions = FindArrayMember(sid, "constraints");
		if (!conditions || conditions->Empty()) {
			continue;
		}

		bool push_explicit = false;
		bool push_implicit = false;

		for (rapidjson::SizeType j = 0; j < conditions->Size(); ++j) {
			const auto& condition = (*conditions)[j];
			if (!condition.IsObject()) {
				continue;
			}
			if (const auto* dests = FindArrayMember(condition, "dests")) {
				if (!dests->Empty() && !destArrayContains(*dests, dest).empty()) {
					push_explicit = true;
				}
			}
			else if (const auto* noDests = FindArrayMember(condition, "nodests")) {
				if (!noDests->Empty() && destArrayContains(*noDests, dest).empty()) {
					push_implicit = true;
				}
			}
		}

		std::string sid_name = pointValue->GetString();
		if (sid_name.empty()) {
			sid_name = "No SID";
		}

		if (push_explicit) {
			explicit_sids.push_back(sid_name);
		}
		else if (push_implicit) {
			implicit_sids.push_back(sid_name);
		}
	}

	std::sort(explicit_sids.begin(), explicit_sids.end());

	explicit_sids.erase(std::unique(explicit_sids.begin(),
		explicit_sids.end()), explicit_sids.end());

	std::sort(implicit_sids.begin(), implicit_sids.end());

	implicit_sids.erase(std::unique(implicit_sids.begin(),
		implicit_sids.end()), implicit_sids.end());

	std::string out;

	if (!explicit_sids.empty()) {
		out += dest + " is valid for: ";
		for (const std::string& sid : explicit_sids) {
			out += sid;
			out += RESULT_SEP;
		}
		out.erase(out.size() - RESULT_SEP.size());
		out += ".";
	}
	if (!implicit_sids.empty()) {
		if (!explicit_sids.empty()) {
			out += " Additionally, " + dest + " may be valid for: ";
		}
		else {
			out += dest + " may be valid for: ";
		}
		for (const std::string& sid : implicit_sids) {
			out += sid;
			out += RESULT_SEP;
		}

		out.erase(out.size() - RESULT_SEP.size());
		out += ".";
	}

	if (out.empty()) {
		out = "No valid SIDs found for " + dest + ".";
	}

	return "Destination. " + out;
}

//==============================================================
// 11. UI / EuroScope interaction
//==============================================================
//Handles departure list menu and menu items
void CVFPCPlugin::OnFunctionCall(int FunctionId, const char*
	ItemString, POINT Pt, RECT Area)
{
	try {
		if (FunctionId == TAG_FUNC_CHECKFP_MENU) {
			OpenPopupList(Area, "Options", 1);
			AddPopupListElement("Show Checks (SUMMARY)", "", TAG_FUNC_CHECKFP_CHECK_SUMMARY);
			AddPopupListElement("Show Checks (FULL)", "", TAG_FUNC_CHECKFP_CHECK_FULL);
			AddPopupListElement("Toggle Override", "", TAG_FUNC_CHECKFP_OVERRIDE);
			AddPopupListElement("Toggle Checks", "", TAG_FUNC_CHECKFP_DISMISS);
		}
		else if (FunctionId == TAG_FUNC_CHECKFP_CHECK_SUMMARY) {
			checkFPDetail(ResultsView::Summary);
		}
		else if (FunctionId == TAG_FUNC_CHECKFP_CHECK_FULL) {
			checkFPDetail(ResultsView::Full);
		}
		else if (FunctionId == TAG_FUNC_CHECKFP_OVERRIDE) {
			EuroScopePlugIn::CFlightPlan flightPlan = FlightPlanSelectASEL();
			if (!flightPlan.IsValid()) {
				SendToConsole(vfpc::urgent, "No flight plan selected.");
				LOG_ERROR("No valid flight plan selected for toggling override");
				return;
			}
			const std::string callsign = flightPlan.GetCallsign();
			{
				std::lock_guard<std::mutex> g(controller_override_mtx_);
				if (controller_override_callsigns_.contains(callsign)) {
					controller_override_callsigns_.erase(callsign);
					LOG_INFO("Override disabled for flight plan: callsign='{}'",
						callsign);
				}
				else {
					controller_override_callsigns_.insert(callsign);
					LOG_INFO("Override enabled for flight plan: callsign='{}'",
						callsign);
				}
			}
		}
		else if (FunctionId == TAG_FUNC_CHECKFP_DISMISS) {
			EuroScopePlugIn::CFlightPlan flightPlan = FlightPlanSelectASEL();

			if (!flightPlan.IsValid()) {
				SendToConsole(vfpc::urgent, "No flight plan selected.");
				LOG_ERROR("No valid flight plan selected for toggling checks");
				return;
			}

			const std::string callsign = flightPlan.GetCallsign();

			{
				std::lock_guard<std::mutex> g(checks_disabled_mtx_);

				if (checks_disabled_callsigns_.contains(callsign)) {
					checks_disabled_callsigns_.erase(callsign);

					LOG_INFO("Validation checks enabled for flight plan: callsign='{}'",
						callsign);
				}
				else {
					checks_disabled_callsigns_.insert(callsign);

					LOG_INFO("Validation checks disabled for flight plan: callsign='{}'",
						callsign);
				}
			}
		}
	}
	catch (const std::exception& ex) {
		LOG_ERROR("Error: {}", ex.what());
	}
	catch (const std::string& ex) {
		LOG_ERROR("Error: {}", ex);
	}
	catch (...) {
		LOG_ERROR("An unexpected error occurred");
	}
}

bool CVFPCPlugin::ChecksEnabledForFlightPlan(
	const EuroScopePlugIn::CFlightPlan& flightPlan)
{
	const std::string callsign = flightPlan.GetCallsign();

	std::lock_guard<std::mutex> g(checks_disabled_mtx_);
	return !checks_disabled_callsigns_.contains(callsign);
}

// Gets flight plan, checks if (S/D)VFR, calls checking algorithms,
// and outputs pass/fail result to departure list item
void CVFPCPlugin::OnGetTagItem(EuroScopePlugIn::CFlightPlan flightPlan,
	EuroScopePlugIn::CRadarTarget RadarTarget,
	int ItemCode,
	int TagData,
	char sItemString[16],
	int* pColorCode,
	COLORREF* pRGB,
	double* pFontSize)
{
	// -----------------------------
	// Disconnect guard
	// -----------------------------
	if (GetConnectionType() == EuroScopePlugIn::CONNECTION_TYPE_NO) {
		// Optional: neutral display
		strcpy_s(sItemString, 16, "OFF");

		if (pRGB) *pRGB = plugin_config_.TAG_GREY;

		return;
	}

	try {
		if (ItemCode != TAG_ITEM_CHECKFP) {
			return;
		}

		strcpy_s(sItemString, 16, "PDG");

		if (pRGB) *pRGB = plugin_config_.TAG_YELLOW;

		const char* origin_cstr = flightPlan.GetFlightPlanData().GetOrigin();
		std::string origin = origin_cstr ? origin_cstr : "";
		origin = to_upper(origin);

		FlightPlanRow row = BuildFlightPlanRow_(flightPlan);

		ProcessTrackedFlightPlan_(row);

		const bool version_ok = validVersion.load(std::memory_order_acquire);

		if (!version_ok) {
			LOG_TRACE("OnGetTagItem: callsign='{}' returning ERR because plugin version is invalid",
				row.callsign);
			strcpy_s(sItemString, 16, "ERR");
			if (pRGB) *pRGB = plugin_config_.TAG_RED;
			return;
		}

		if (!IsDepartureAirportSelected_(origin)) {
			strcpy_s(sItemString, 16, "OFF");
			if (pRGB) *pRGB = plugin_config_.TAG_GREY;
			return;
		}

		if (!ChecksEnabledForFlightPlan(flightPlan)) {
			strcpy_s(sItemString, 16, "OFF");
			if (pRGB) *pRGB = plugin_config_.TAG_GREY;
			return;
		}

		{
			std::lock_guard<std::mutex> g(controller_override_mtx_);
			if (controller_override_callsigns_.contains(row.callsign)) {
				strcpy_s(sItemString, 16, "OVR");
				if (pColorCode) {
					*pColorCode = EuroScopePlugIn::TAG_COLOR_RGB_DEFINED;
				}
				if (pRGB) {
					*pRGB = plugin_config_.TAG_CYAN;
				}
				return;
			}
		}

		ValidationResult result = MakePendingResult_(row.callsign, "PDG", "Validation pending.");
		{
			std::lock_guard<std::mutex> g(tracked_flightplans_mtx_);
			auto it = tracked_flightplans_.find(row.callsign);
			if (it != tracked_flightplans_.end()) {
				result = it->second.last_result;
			}
		}
		ApplyTagDisplayFromResult_(result, sItemString, pColorCode, pRGB);
	}
	catch (const std::exception& ex) {
		LOG_ERROR("OnGetTagItem exception : {}", ex.what());
		strcpy_s(sItemString, 16, "ERR");
		if (pRGB) *pRGB = plugin_config_.TAG_RED;
	}
	catch (const std::string& ex) {
		LOG_ERROR("OnGetTagItem string exception: {}", ex);
		strcpy_s(sItemString, 16, "ERR");
		if (pRGB) *pRGB = plugin_config_.TAG_RED;
	}
	catch (...) {
		LOG_ERROR("OnGetTagItem unknown exception");
		strcpy_s(sItemString, 16, "ERR");
		if (pRGB) *pRGB = plugin_config_.TAG_RED;
	}
}

void CVFPCPlugin::ShowConfigStatus_()
{
	SendToConsole(vfpc::urgent, "VFPC config status");

	if (plugin_config_.config_warnings.empty()) {
		SendToConsole("Config warnings: none");
		return;
	}

	std::string warnings_text = fmt::format("Config warnings: {}",
		plugin_config_.config_warnings.size());
	SendToConsole(warnings_text.c_str(), false);

	for (const auto& warning : plugin_config_.config_warnings) {
		SendToConsole("- {}", warning);
	}
}

//Handles console commands
bool CVFPCPlugin::OnCompileCommand(const char* sCommandLine) {
	try {
		const std::string command = normalize_callsign(sCommandLine ? sCommandLine : "");
		if (command == ".VFPC SCOPE RELOAD") {
			if (GetConnectionType() == EuroScopePlugIn::CONNECTION_TYPE_NO) {
				SendToConsole(vfpc::urgent, "Connect to EuroScope before refreshing Runway Activity scope.");
				return true;
			}
			SendToConsole(vfpc::urgent, "Refreshing Runway Activity scope.");
			RefreshDepartureAirports_();
			return true;
		}
		if (command == ".VFPC SCOPE") {
			SendToConsole("{}", ControllerScopeDescription_());
			return true;
		}
#ifdef _DEBUG
		//Restart Automatic Data Loading - developer/debug builds only
		if (startsWith((COMMAND_PREFIX + LOAD_COMMAND).c_str(), sCommandLine))
		{
			fileLoad = false;
			autoLoad = true;
			relCount = 0;

			SendToConsole(vfpc::urgent, "Auto-Load Activated. Requesting airport data from API.");
			LOG_INFO("Auto-load activated; API reload requested.");

			getSids();
			return true;
		}
		//Disable API and load from Sid.json file - developer/debug builds only
		else if (startsWith((COMMAND_PREFIX + FILE_COMMAND).c_str(), sCommandLine))
		{
			autoLoad = false;
			fileLoad = true;

			SendToConsole(vfpc::urgent, "Attempting to load from File: {}", DATA_FILE);
			LOG_INFO("Will now load from File: {}", DATA_FILE);

			getSids();
			return true;
		}
		else
#endif
		if (startsWith((COMMAND_PREFIX + CONFIG_COMMAND).c_str(), sCommandLine)) {
			ShowConfigStatus_();
			return true;
		}
		else if (startsWith((COMMAND_PREFIX + TRACE_COMMAND).c_str(), sCommandLine)) {
			auto lg = spdlog::default_logger();

			if (!lg) {
				SendToConsole(vfpc::urgent, "VFPC logger not initialised");
				return true;
			}
			lg->set_level(spdlog::level::trace);
			spdlog::set_level(spdlog::level::trace);

			SendToConsole("VFPC logging set to TRACE");
			LOG_INFO("Runtime log level changed to TRACE");
			return true;
		}
		else if (startsWith((COMMAND_PREFIX + NODEBUG_COMMAND).c_str(), sCommandLine)) {
			auto lg = spdlog::default_logger();

			if (!lg) {
				SendToConsole(vfpc::urgent, "VFPC logger not initialised");
				return true;
			}
			lg->set_level(spdlog::level::info);
			spdlog::set_level(spdlog::level::info);   // also sets global level

			SendToConsole("VFPC logging set to NO DEBUG");
			LOG_INFO("Runtime log level changed to NO DEBUG");
			return true;
		}
	}
	catch (const std::exception& ex) {
		LOG_ERROR("Error: {}", ex.what());
	}
	catch (const std::string& ex) {
		LOG_ERROR("Error: {}", ex);
	}
	catch (...) {
		LOG_ERROR("Error", "An unexpected error occured");
	}
	return false;
}

void CVFPCPlugin::checkFPDetail(ResultsView view)
{
	try {
		if (!validVersion.load(std::memory_order_acquire)) {
			SendToConsole(vfpc::urgent, "VFPC is disabled.");
			return;
		}

		EuroScopePlugIn::CFlightPlan flightPlan = FlightPlanSelectASEL();
		if (!flightPlan.IsValid()) {
			SendToConsole(vfpc::urgent, "No flight plan selected.");
			return;
		}

		FlightPlanRow row = BuildFlightPlanRow_(flightPlan);
		ProcessTrackedFlightPlan_(row);
		ValidationResult result = MakePendingResult_(row.callsign, "PDG", "No cached validation result yet.");
		{
			std::lock_guard<std::mutex> g(tracked_flightplans_mtx_);
			auto it = tracked_flightplans_.find(row.callsign);
			if (it != tracked_flightplans_.end()) {
				result = it->second.last_result;
			}
		}
		OutputValidationResultToConsole_(result, view);
	}
	catch (const std::exception& ex) {
		LOG_ERROR("checkFPDetail error: {}", ex.what());
		SendToConsole(vfpc::urgent, "Error showing flight plan details.");
	}
	catch (...) {
		LOG_ERROR("checkFPDetail unknown error");
		SendToConsole(vfpc::urgent, "Unexpected error showing flight plan details.");
	}
}

//==============================================================
// 12. Main coordinator
//==============================================================
void CVFPCPlugin::OnTimer(int Counter)
{
	// Practical host callback context; exact SDK affinity/unload exclusion remain unconfirmed.
	// Drain even when version checking failed or the session is disconnected.
	DrainWorkerNotifications_();
	if (!is_initialised || !version_checked.load(std::memory_order_acquire) ||
		!validVersion.load(std::memory_order_acquire)) return;
	try {
		const bool connected = GetConnectionType() != EuroScopePlugIn::CONNECTION_TYPE_NO;
		if (!connected) {
			if (!disconnect_cleanup_done_) {
				disconnect_cleanup_done_ = true;
				airport_generation_.fetch_add(1, std::memory_order_acq_rel);
				if (airport_thread_.joinable()) airport_thread_.request_stop();
				airport_reload_requested_.store(false, std::memory_order_release);
				PublishAirportSnapshot_(nullptr, "disconnect");
				{
					std::lock_guard<std::mutex> g(active_mtx_);
					departure_airports_.clear();
					departure_selection_initialised_ = false;
					controller_scope_description_ = "Disconnected: validation paused.";
				}
				ResetTrackedFlightPlans_();
				LOG_INFO("User logged off from EuroScope...");
			}
			session_state_ = SessionState::Disconnected;
			return;
		}
		if (session_state_ == SessionState::Disconnected) {
			session_state_ = SessionState::Connected;
			disconnect_cleanup_done_ = false;
			LOG_INFO("User connected to EuroScope...");
		}
		// Sample callbacks first, then issue at most one diagnostic per session.
		MaybeWarnUnknownEngineTypes_();
		// Priming can change activity without the dialog callback.
		// Refresh before accepting completed airport data.
		const auto now = std::chrono::steady_clock::now();
		if (!departure_selection_initialised_ ||
			now - last_departure_scan_ >= std::chrono::seconds(5))
		{
			RefreshDepartureAirports_();
		}

		if (pending_ready_.load(std::memory_order_acquire)) {
			AirportSnapshots completed;
			std::vector<std::string> failures;
			unsigned long long generation;
			{
				std::lock_guard lk(pending_mtx_);
				completed.swap(pending_snapshots_);
				failures.swap(pending_failures_);
				generation = pending_generation_;
				pending_ready_.store(false, std::memory_order_release);
			}
			airport_load_inflight_.store(false, std::memory_order_release);
			if (generation == airport_generation_.load(std::memory_order_acquire)) {
				for (const auto& [airport, snap] : completed) PublishAirportSnapshot_(snap, "worker result");
				for (const auto& airport : failures) SendToConsole(vfpc::urgent,
					"vFPC could not load data for {}. Its flights remain pending; other selected airports are unaffected.", airport);
				RevalidateTrackedFlightPlans_("selected airport data loaded");
			}
			else LOG_DEBUG("Discarding airport results for superseded selection generation {}", generation);
		}
		PruneTrackedFlightPlans_();
		if (!airport_load_inflight_.load(std::memory_order_acquire) &&
			airport_reload_requested_.exchange(false, std::memory_order_acq_rel)) {
			std::vector<std::string> airports;
			{
				std::lock_guard<std::mutex> g(active_mtx_);
				for (const auto& airport : departure_airports_)
					if (!airport_snapshots_.contains(airport)) airports.push_back(airport);
			}
			if (airports.empty()) return;
			const auto generation = airport_generation_.load(std::memory_order_acquire);
			const SidSource source = fileLoad ? SidSource::File : SidSource::DataServer;
			airport_load_inflight_.store(true, std::memory_order_release);
			airport_thread_ = std::jthread([this, airports, generation, source](std::stop_token st) {
				AirportSnapshots completed;
				std::vector<std::string> failures;
				for (const auto& airport : airports) {
					if (st.stop_requested()) break;
					try {
						auto snap = std::make_shared<AirportValidationData>();
						static std::atomic<unsigned long long> next_snapshot_id{ 1 };
						snap->snapshot_id = next_snapshot_id.fetch_add(1, std::memory_order_relaxed);
						snap->requested_airport = airport;
						snap->load_source = source == SidSource::File ? "file" : "server";
						const bool ok = FetchSidsInto_(source, airport, st, snap->airport_json);
						if (st.stop_requested()) break;
						if (ok && snap->airport_json.IsObject()) completed[airport] = std::move(snap);
						else failures.push_back(airport);
						LOG_INFO("Airport data load: airport='{}' ok={} generation={}", airport, ok, generation);
					}
					catch (const std::exception& ex) {
						LOG_ERROR("Airport data load failed: airport='{}' error='{}'", airport, ex.what());
						failures.push_back(airport);
					}
					catch (...) {
						LOG_ERROR("Airport data load failed: airport='{}' unknown error", airport);
						failures.push_back(airport);
					}
				}
				std::lock_guard lk(pending_mtx_);
				pending_snapshots_ = std::move(completed);
				pending_failures_ = std::move(failures);
				pending_generation_ = generation;
				pending_ready_.store(true, std::memory_order_release);
			});
		}
		last_update = Counter;
	}
	catch (const std::exception& ex) { LOG_ERROR("Exception in OnTimer: {}", ex.what()); }
	catch (...) { LOG_ERROR("Unknown exception in OnTimer."); }

}
