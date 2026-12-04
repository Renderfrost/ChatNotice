#include <Geode/Geode.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/modify/MenuLayer.hpp>

using namespace geode::prelude;

static std::unordered_map<std::string, std::string> s_threadFingerprintMap;
static bool s_threadsInitialized = false;

static std::string s_lastNotifID = "";
static bool s_notifsInitialized = false;
static bool s_pollerStarted = false;

enum class NoticeType {
    DM,
    GroupChat,
    Notification
};

std::vector<std::string> splitStr(std::string const& str, char delim) {
    std::vector<std::string> parts;
    std::stringstream ss(str);
    std::string item;
    while (std::getline(ss, item, delim)) {
        parts.push_back(item);
    }
    return parts;
}

std::unordered_map<std::string, std::string> parseKVEntry(std::string const& entry) {
    std::unordered_map<std::string, std::string> map;
    auto parts = splitStr(entry, ':');
    for (size_t i = 0; i + 1 < parts.size(); i += 2) {
        map[parts[i]] = parts[i + 1];
    }
    return map;
}

std::string decodeBase64(std::string const& encoded) {
    if (encoded.empty()) return "";
    return cocos2d::ZipUtils::base64URLDecode(encoded);
}

class ToastClickHandler : public CCObject {
public:
    NoticeType m_type;

    static ToastClickHandler* create(NoticeType type) {
        auto ret = new ToastClickHandler();
        ret->m_type = type;
        ret->autorelease();
        return ret;
    }

    void onClickToast(CCObject* sender) {
        if (m_type == NoticeType::Notification) {
            auto am = GJAccountManager::sharedState();
            if (am && am->m_accountID > 0) {
                if (auto profile = ProfilePage::create(am->m_accountID, true)) {
                    profile->show();
                }
            }
        } else {
            if (auto page = MessageThreadsPage::create()) {
                page->show();
            }
        }

        if (auto btn = typeinfo_cast<CCNode*>(sender)) {
            if (auto menu = btn->getParent()) {
                menu->removeFromParent();
            }
        }
    }
};

void showCustomCornerToast(NoticeType type, std::string const& title, std::string const& subtitle) {
    bool hideInGameplay = Mod::get()->getSettingValue<bool>("hide-in-gameplay");
    if (hideInGameplay && PlayLayer::get() != nullptr) {
        return;
    }

    auto scene = CCDirector::sharedDirector()->getRunningScene();
    if (!scene) return;

    auto winSize = CCDirector::sharedDirector()->getWinSize();

    auto box = CCScale9Sprite::create("square02b_001.png");
    box->setContentSize({ 215.f, 52.f });
    box->setOpacity(235);

    if (type == NoticeType::Notification) {
        box->setColor({ 15, 25, 42 });
    } else if (type == NoticeType::GroupChat) {
        box->setColor({ 22, 18, 38 });
    } else {
        box->setColor({ 16, 16, 28 });
    }

    const char* spriteName = (type == NoticeType::Notification) ? "GJ_infoIcon_001.png" : "GJ_chatBtn_001.png";
    auto icon = CCSprite::createWithSpriteFrameName(spriteName);
    if (icon) {
        icon->setScale(type == NoticeType::Notification ? 0.85f : 0.55f);
        icon->setPosition({ 25.f, 26.f });
        box->addChild(icon);
    }

    auto titleLabel = CCLabelBMFont::create(title.c_str(), "goldFont.fnt");
    titleLabel->setScale(0.45f);
    titleLabel->setAnchorPoint({ 0.f, 0.5f });
    titleLabel->setPosition({ 48.f, 34.f });
    box->addChild(titleLabel);

    auto subLabel = CCLabelBMFont::create(subtitle.c_str(), "bigFont.fnt");
    subLabel->setScale(0.30f);
    subLabel->setAnchorPoint({ 0.f, 0.5f });
    subLabel->setPosition({ 48.f, 17.f });
    subLabel->limitLabelWidth(156.f, 0.30f, 0.15f);
    box->addChild(subLabel);

    auto handler = ToastClickHandler::create(type);
    auto button = CCMenuItemSpriteExtra::create(
        box,
        handler,
        menu_selector(ToastClickHandler::onClickToast)
    );
    button->setSizeMult(1.05f);

    auto menu = CCMenu::create();
    menu->setPosition({ 0.f, 0.f });
    menu->setZOrder(9999);
    menu->addChild(button);

    float targetX = winSize.width - 118.f;
    float offscreenX = winSize.width + 125.f;
    float posY = winSize.height - 36.f;

    button->setPosition({ offscreenX, posY });
    scene->addChild(menu);

    FMODAudioEngine::sharedEngine()->playEffect("achievement_01.ogg");

    button->runAction(CCSequence::create(
        CCEaseBackOut::create(CCMoveTo::create(0.4f, { targetX, posY })),
        CCDelayTime::create(4.5f),
        CCEaseBackIn::create(CCMoveTo::create(0.35f, { offscreenX, posY })),
        CCCallFunc::create(menu, callfunc_selector(CCNode::removeFromParent)),
        nullptr
    ));
}

class MessagePoller : public CCObject {
public:
    void checkServer(float dt) {
        bool hideInGameplay = Mod::get()->getSettingValue<bool>("hide-in-gameplay");
        if (hideInGameplay && PlayLayer::get() != nullptr) {
            return;
        }

        auto am = GJAccountManager::sharedState();
        if (am && am->m_accountID > 0) {
            if (auto glm = GameLevelManager::sharedState()) {
                glm->getThreads(0, "", 0, "");
                glm->getNotifications(0, 0);
            }
        }
    }
};

class $modify(ChatNoticeMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;

        if (!s_pollerStarted) {
            s_pollerStarted = true;
            auto poller = new MessagePoller();
            poller->checkServer(0.f);

            CCDirector::sharedDirector()->getScheduler()->scheduleSelector(
                schedule_selector(MessagePoller::checkServer),
                poller,
                10.0f,
                false
            );
        }
        return true;
    }
};

class $modify(ChatNoticeLevelManager, GameLevelManager) {
    void onGetThreadsCompleted(std::string response, std::string tag) {
        GameLevelManager::onGetThreadsCompleted(response, tag);

        if (response.empty() || response == "-1" || response.find(':') == std::string::npos) {
            return;
        }

        auto mainSections = splitStr(response, '#');
        std::string threadsSection = mainSections[0];

        auto threads = splitStr(threadsSection, '|');
        for (auto const& entry : threads) {
            if (entry.empty()) continue;

            auto parts = splitStr(entry, ':');
            if (parts.size() < 7) continue;

            std::string threadID = parts[0];
            std::string rawUserName = parts[2];
            std::string rawGroupName = parts[3];
            std::string unreadCount = parts[4];
            std::string lastSenderID = parts[5];

            if (threadID.empty()) continue;

            std::string fingerprint = unreadCount + ":" + lastSenderID;
            for (size_t i = 7; i < parts.size(); ++i) {
                fingerprint += ":" + parts[i];
            }

            if (!s_threadsInitialized) {
                s_threadFingerprintMap[threadID] = fingerprint;
                continue;
            }

            std::string prevFingerprint = s_threadFingerprintMap.contains(threadID) ? s_threadFingerprintMap[threadID] : "";
            s_threadFingerprintMap[threadID] = fingerprint;

            if (fingerprint != prevFingerprint) {
                auto am = GJAccountManager::sharedState();
                if (am && std::to_string(am->m_accountID) == lastSenderID) {
                    continue;
                }

                if (unreadCount == "0") {
                    continue;
                }

                std::string groupName = decodeBase64(rawGroupName);
                std::string senderName = decodeBase64(rawUserName);

                if (!groupName.empty()) {
                    showCustomCornerToast(
                        NoticeType::GroupChat,
                        "Group Message",
                        fmt::format("In {} (Click)", groupName)
                    );
                } else if (!senderName.empty()) {
                    showCustomCornerToast(
                        NoticeType::DM,
                        "New DM",
                        fmt::format("From {} (Click)", senderName)
                    );
                } else {
                    showCustomCornerToast(
                        NoticeType::DM,
                        "New DM",
                        "Click to open chats!"
                    );
                }
            }
        }

        s_threadsInitialized = true;
    }

    void onGetNotificationsCompleted(std::string response, std::string tag) {
        GameLevelManager::onGetNotificationsCompleted(response, tag);

        if (response.empty() || response == "-1" || response.find(':') == std::string::npos) {
            return;
        }

        size_t entryEnd = response.find_first_of("|#");
        std::string firstEntry = (entryEnd == std::string::npos) ? response : response.substr(0, entryEnd);
        auto kv = parseKVEntry(firstEntry);

        if (!kv.contains("1") || kv["1"].empty()) return;
        std::string notifID = kv["1"];

        if (!s_notifsInitialized) {
            s_lastNotifID = notifID;
            s_notifsInitialized = true;
            return;
        }

        if (notifID != s_lastNotifID) {
            s_lastNotifID = notifID;
            std::string fromUser = kv.contains("16") ? kv["16"] : "";
            std::string sub = !fromUser.empty()
                ? fmt::format("From {} (Click)", fromUser)
                : "New activity! (Click)";

            showCustomCornerToast(
                NoticeType::Notification,
                "Notification",
                sub
            );
        }
    }
};
