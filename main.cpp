#include <Geode/Geode.hpp>
#include <Geode/modify/LevelBrowserLayer.hpp>
#include <Geode/utils/web.hpp>

#include <algorithm>
#include <set>
#include <sstream>
#include <tuple>

using namespace geode::prelude;

// ---------------------------------------------------------------------------
// Prompt for the model
// ---------------------------------------------------------------------------

static std::string buildSystemPrompt(int maxLength) {
	std::ostringstream ss;
	ss << R"(You design Geometry Dash level layouts (cube gamemode only, normal speed).
Reply with ONLY a JSON object, no markdown, no commentary:
{"name": "short level name", "objects": [{"id": 8, "x": 20, "y": 0}, ...]}

Coordinates are in grid units (1 unit = 1 block). x grows to the right and starts at 12 (leave a safe run-up).
y = 0 is the first row directly above the ground. y = 1 is one block higher, and so on.

Allowed object ids:
1   solid block (1x1)
8   spike (1x1)
39  small spike (half height)
35  yellow jump pad
36  yellow jump orb
140 pink jump pad

Rules:
- The ground already exists, do not place ground blocks.
- A cube jumps about 2 blocks high and about 6 blocks far. Every obstacle must be beatable.
- Spikes go on the ground (y = 0) or on top of a block (y = block y + 1).
- Never place more than 3 spikes in a row without a landing spot. Leave at least 3 free blocks between spike groups.
- Use blocks for platforms and stairs, pads/orbs for higher jumps. Vary the rhythm.
- Keep the layout fair: no blind jumps, no impossible gaps.
- Keep the level between 100 and )" << maxLength << R"( blocks long and under 700 objects.)";
	return ss.str();
}

// ---------------------------------------------------------------------------
// Level string building
// ---------------------------------------------------------------------------

static const std::set<int> ALLOWED_IDS = {1, 8, 39, 35, 36, 140};

static const char* LEVEL_HEADER =
	"kA13,0,kA15,0,kA16,0,kA14,,kA6,0,kA7,0,kA25,0,kA17,0,kA18,0,kS39,0,"
	"kA2,0,kA3,0,kA8,0,kA4,0,kA9,0,kA10,0,kA22,0,kA23,0,kA24,0,kA27,1,"
	"kA40,1,kA41,1,kA42,1,kA28,0,kA29,0,kA31,1,kA32,1,kA36,0,kA43,0,"
	"kA44,0,kA45,1,kA46,0,kA33,1,kA34,1,kA35,0,kA37,1,kA38,1,kA39,1,"
	"kA19,0,kA26,0,kA20,0,kA21,0,kA11,0;";

struct BuiltLevel {
	std::string name;
	std::string levelString;
	size_t objectCount = 0;
};

static Result<BuiltLevel> buildLevelFromModelText(std::string text, int maxLength) {
	// Strip anything around the JSON object (code fences, stray text).
	auto first = text.find('{');
	auto last = text.rfind('}');
	if (first == std::string::npos || last == std::string::npos || last < first) {
		return Err("The model did not return JSON");
	}
	text = text.substr(first, last - first + 1);

	auto parsed = matjson::parse(text);
	if (!parsed) {
		return Err("Could not parse the model's JSON");
	}
	auto root = parsed.unwrap();

	if (!root["objects"].isArray()) {
		return Err("JSON has no \"objects\" array");
	}
	auto objects = root["objects"].asArray().unwrapOr(std::vector<matjson::Value>{});

	BuiltLevel out;
	out.name = root["name"].asString().unwrapOr("AI Level");
	if (out.name.empty()) out.name = "AI Level";
	if (out.name.size() > 30) out.name = out.name.substr(0, 30);

	std::set<std::tuple<int, int>> used;
	std::ostringstream body;
	body << LEVEL_HEADER;

	for (auto& obj : objects) {
		int id = static_cast<int>(obj["id"].asInt().unwrapOr(0));
		int gx = static_cast<int>(obj["x"].asInt().unwrapOr(-1));
		int gy = static_cast<int>(obj["y"].asInt().unwrapOr(-1));

		if (!ALLOWED_IDS.contains(id)) continue;
		if (gx < 10 || gx > maxLength + 12) continue;
		if (gy < 0 || gy > 14) continue;
		if (!used.insert({gx, gy}).second) continue; // no duplicates on one cell
		if (out.objectCount >= 1500) break;

		// grid -> editor pixels (30 px per block, object origin is the cell center)
		int px = gx * 30 + 15;
		int py = gy * 30 + 15;
		body << "1," << id << ",2," << px << ",3," << py << ";";
		out.objectCount++;
	}

	if (out.objectCount == 0) {
		return Err("The model returned no valid objects");
	}

	out.levelString = body.str();
	return Ok(out);
}

static void openGeneratedLevel(BuiltLevel const& built, std::string const& prompt) {
	auto level = GJGameLevel::create();
	level->m_levelName = built.name;
	level->m_levelDesc = "";
	level->m_levelString = ZipUtils::compressString(built.levelString, false, 0);
	level->m_levelType = GJLevelType::Editor;
	level->m_isEditable = true;

	LocalLevelManager::get()->m_localLevels->insertObject(level, 0);

	auto scene = EditLevelLayer::scene(level);
	CCDirector::get()->replaceScene(CCTransitionFade::create(0.5f, scene));
}

// ---------------------------------------------------------------------------
// Prompt popup
// ---------------------------------------------------------------------------

class AIPromptPopup : public Popup<> {
protected:
	TextInput* m_input = nullptr;
	CCMenuItemSpriteExtra* m_button = nullptr;
	EventListener<web::WebTask> m_listener;
	bool m_busy = false;

	bool setup() override {
		this->setTitle("AI Level Generator");

		m_input = TextInput::create(320.f, "Describe your level...", "chatFont.fnt");
		m_input->setMaxCharCount(300);
		m_mainLayer->addChildAtPosition(m_input, Anchor::Center, {0.f, 10.f});

		auto spr = ButtonSprite::create("Generate");
		m_button = CCMenuItemSpriteExtra::create(spr, this, menu_selector(AIPromptPopup::onGenerate));
		m_buttonMenu->addChildAtPosition(m_button, Anchor::Bottom, {0.f, 35.f});

		m_listener.bind([this](web::WebTask::Event* e) {
			if (auto* res = e->getValue()) {
				this->onResponse(*res);
			}
			else if (e->isCancelled()) {
				this->finish();
				Notification::create("Request cancelled", NotificationIcon::Error)->show();
			}
		});

		return true;
	}

	void finish() {
		m_busy = false;
		if (m_button) m_button->setEnabled(true);
	}

	void onGenerate(CCObject*) {
		if (m_busy) return;

		auto prompt = m_input->getString();
		if (prompt.empty()) {
			Notification::create("Write a level description first", NotificationIcon::Warning)->show();
			return;
		}

		auto apiKey = Mod::get()->getSettingValue<std::string>("api-key");
		if (apiKey.empty()) {
			FLAlertLayer::create(
				"No API key",
				"Open the mod settings and paste your Anthropic API key.",
				"OK"
			)->show();
			return;
		}

		auto model = Mod::get()->getSettingValue<std::string>("model");
		auto maxLength = static_cast<int>(Mod::get()->getSettingValue<int64_t>("max-length"));

		auto body = matjson::makeObject({
			{"model", model},
			{"max_tokens", 8000},
			{"system", buildSystemPrompt(maxLength)},
			{"messages", std::vector<matjson::Value>{
				matjson::makeObject({
					{"role", "user"},
					{"content", "Design this level: " + prompt}
				})
			}}
		});

		auto req = web::WebRequest();
		req.header("x-api-key", apiKey);
		req.header("anthropic-version", "2023-06-01");
		req.header("content-type", "application/json");
		req.timeout(std::chrono::seconds(180));
		req.bodyJSON(body);

		m_busy = true;
		m_button->setEnabled(false);
		Notification::create("Generating level... this can take up to a minute", NotificationIcon::Loading)->show();

		m_listener.setFilter(req.post("https://api.anthropic.com/v1/messages"));
	}

	void onResponse(web::WebResponse& res) {
		if (!res.ok()) {
			this->finish();
			auto errText = res.string().unwrapOr("");
			FLAlertLayer::create(
				"Request failed",
				fmt::format("HTTP {}\n{}", res.code(), errText.substr(0, 300)),
				"OK"
			)->show();
			return;
		}

		auto json = res.json();
		if (!json) {
			this->finish();
			FLAlertLayer::create("Error", "The API returned invalid JSON.", "OK")->show();
			return;
		}
		auto value = json.unwrap();

		std::string text;
		if (value["content"].isArray()) {
			for (auto& block : value["content"].asArray().unwrapOr(std::vector<matjson::Value>{})) {
				if (block["type"].asString().unwrapOr("") == "text") {
					text += block["text"].asString().unwrapOr("");
				}
			}
		}

		auto maxLength = static_cast<int>(Mod::get()->getSettingValue<int64_t>("max-length"));
		auto built = buildLevelFromModelText(text, maxLength);
		if (!built) {
			this->finish();
			FLAlertLayer::create("Generation failed", built.unwrapErr(), "OK")->show();
			return;
		}

		openGeneratedLevel(built.unwrap(), m_input->getString());
	}

public:
	static AIPromptPopup* create() {
		auto ret = new AIPromptPopup();
		if (ret->initAnchored(360.f, 160.f)) {
			ret->autorelease();
			return ret;
		}
		delete ret;
		return nullptr;
	}
};

// ---------------------------------------------------------------------------
// Button in "My Levels"
// ---------------------------------------------------------------------------

class $modify(AILevelBrowser, LevelBrowserLayer) {
	bool init(GJSearchObject* search) {
		if (!LevelBrowserLayer::init(search)) return false;

		if (search->m_searchType != SearchType::MyLevels) return true;

		auto menu = CCMenu::create();
		auto spr = ButtonSprite::create("AI");
		auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(AILevelBrowser::onAIButton));
		menu->addChild(btn);

		auto winSize = CCDirector::get()->getWinSize();
		menu->setPosition({winSize.width - 40.f, 90.f});
		this->addChild(menu);

		return true;
	}

	void onAIButton(CCObject*) {
		if (auto popup = AIPromptPopup::create()) popup->show();
	}
};
