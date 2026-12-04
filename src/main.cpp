#include <Geode/Geode.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/ui/OverlayManager.hpp>

using namespace geode::prelude;

enum class NoticeType {
    DM,
    GroupChat,
    Notification
};

class NoticeOverlay : public CCNode {
protected:
    std::unordered_map<std::string, std::string> m_threadState;
    std::string m_lastNotifID;
    bool m_threadsReady = false;
    bool m_notifsReady = false;

    bool init() override {
        if (!CCNode::init()) return false;
        this->setID("chat-notice-overlay"_spr);

        float interval = static_cast<float>(Mod::get()->getSettingValue<int64_t>("check-interval"));
        this->schedule(schedule_selector(NoticeOverlay::onPollTimer), interval);
        this->onPollTimer(0.f);
        return true;
    }

    void onPollTimer(float) {
        if (Mod::get()->getSettingValue<bool>("hide-in-gameplay") && PlayLayer::get()) {
            return;
        }

        auto am = GJAccountManager::get();
        auto glm = GameLevelManager::get();
        if (am && glm && am->m_accountID > 0) {
            glm->getThreads(0, "", 0, "");
            glm->getNotifications(0, 0);
        }
    }

public:
    static NoticeOverlay* create() {
        auto ret = new NoticeOverlay();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    void showToast(NoticeType type, std::string const& title, std::string const& subtitle) {
        if (Mod::get()->getSettingValue<bool>("hide-in-gameplay") && PlayLayer::get()) {
            return;
        }

        auto winSize = CCDirector::get()->getWinSize();

        auto bg = CCScale9Sprite::create("square02b_001.png");
        bg->setContentSize({ 215.f, 52.f });
        bg->setOpacity(235);
        bg->setColor(type == NoticeType::Notification ? ccColor3B{ 15, 25, 42 } : ccColor3B{ 18, 16, 30 });

        auto iconName = type == NoticeType::Notification ? "GJ_infoIcon_001.png" : "GJ_chatBtn_001.png";
        if (auto icon = CCSprite::createWithSpriteFrameName(iconName)) {
            icon->setScale(type == NoticeType::Notification ? 0.85f : 0.55f);
            icon->setPosition({ 25.f, 26.f });
            bg->addChild(icon);
        }

        auto titleLabel = CCLabelBMFont::create(title.c_str(), "goldFont.fnt");
        titleLabel->setScale(0.45f);
        titleLabel->setAnchorPoint({ 0.f, 0.5f });
        titleLabel->setPosition({ 48.f, 34.f });
        bg->addChild(titleLabel);

        auto subLabel = CCLabelBMFont::create(subtitle.c_str(), "bigFont.fnt");
        subLabel->setScale(0.30f);
        subLabel->setAnchorPoint({ 0.f, 0.5f });
        subLabel->setPosition({ 48.f, 17.f });
        subLabel->limitLabelWidth(156.f, 0.30f, 0.15f);
        bg->addChild(subLabel);

        auto menu = CCMenu::create();
        menu->setPosition({ 0.f, 0.f });

        auto btn = CCMenuItemExt::createSpriteExtra(bg, [type, menu](auto) {
            if (type == NoticeType::Notification) {
                if (auto am = GJAccountManager::get(); am && am->m_accountID > 0) {
                    if (auto profile = ProfilePage::create(am->m_accountID, true)) {
                        profile->show();
                    }
                }
            } else {
                if (auto page = MessageThreadsPage::create()) {
                    page->show();
                }
            }
            menu->removeFromParent();
        });
        btn->setSizeMult(1.05f);
        menu->addChild(btn);
        this->addChild(menu);

        float targetX = winSize.width - 118.f;
        float hiddenX = winSize.width + 125.f;
        float posY = winSize.height - 36.f;

        btn->setPosition({ hiddenX, posY });

        if (Mod::get()->getSettingValue<bool>("play-sound")) {
            FMODAudioEngine::sharedEngine()->playEffect("achievement_01.ogg");
        }

        btn->runAction(CCSequence::create(
            CCEaseBackOut::create(CCMoveTo::create(0.4f, { targetX, posY })),
            CCDelayTime::create(4.5f),
            CCEaseBackIn::create(CCMoveTo::create(0.35f, { hiddenX, posY })),
            CallFuncExt::create([menu] { menu->removeFromParent(); }),
            nullptr
        ));
    }

    void handleThreadsResponse(std::string const& response) {
        if (response.empty() || response == "-1" || response.find(':') == std::string::npos) {
            return;
        }

        auto sections = utils::string::split(response, "#");
        auto am = GJAccountManager::get();
        std::string myID = am ? std::to_string(am->m_accountID) : "";

        for (auto const& entry : utils::string::split(sections[0], "|")) {
            auto parts = utils::string::split(entry, ":");
            if (parts.size() < 7 || parts[0].empty()) continue;

            std::string const& threadID = parts[0];
            std::string const& unreadCount = parts[4];
            std::string const& lastSenderID = parts[5];

            // Skip index 6 (relative timestamp like "3 minutes") so time ticks do not re-trigger alerts
            std::string fingerprint = unreadCount + ":" + lastSenderID;
            for (size_t i = 7; i < parts.size(); ++i) {
                fingerprint += ":" + parts[i];
            }

            if (!m_threadsReady) {
                m_threadState[threadID] = fingerprint;
                continue;
            }

            auto it = m_threadState.find(threadID);
            bool changed = (it == m_threadState.end() || it->second != fingerprint);
            m_threadState[threadID] = fingerprint;

            if (!changed || unreadCount == "0" || (!myID.empty() && lastSenderID == myID)) {
                continue;
            }

            std::string groupName = parts[3].empty() ? "" : cocos2d::ZipUtils::base64URLDecode(parts[3]);
            std::string senderName = parts[2].empty() ? "" : cocos2d::ZipUtils::base64URLDecode(parts[2]);

            if (!groupName.empty()) {
                this->showToast(NoticeType::GroupChat, "Group Message", fmt::format("In {} (Click)", groupName));
            } else if (!senderName.empty()) {
                this->showToast(NoticeType::DM, "New DM", fmt::format("From {} (Click)", senderName));
            } else {
                this->showToast(NoticeType::DM, "New DM", "Click to open chats!");
            }
        }

        m_threadsReady = true;
    }

    void handleNotificationsResponse(std::string const& response) {
        if (response.empty() || response == "-1" || response.find(':') == std::string::npos) {
            return;
        }

        auto entries = utils::string::split(utils::string::split(response, "#")[0], "|");
        if (entries.empty()) return;

        auto kv = utils::string::split(entries[0], ":");
        std::string notifID;
        std::string fromUser;

        for (size_t i = 0; i + 1 < kv.size(); i += 2) {
            if (kv[i] == "1") notifID = kv[i + 1];
            else if (kv[i] == "16") fromUser = kv[i + 1];
        }

        if (notifID.empty()) return;

        if (!m_notifsReady) {
            m_lastNotifID = notifID;
            m_notifsReady = true;
            return;
        }

        if (notifID != m_lastNotifID) {
            m_lastNotifID = notifID;
            std::string sub = fromUser.empty() ? "New activity! (Click)" : fmt::format("From {} (Click)", fromUser);
            this->showToast(NoticeType::Notification, "Notification", sub);
        }
    }
};

static NoticeOverlay* getNoticeOverlay() {
    auto overlay = OverlayManager::get();
    if (!overlay) return nullptr;

    if (auto existing = typeinfo_cast<NoticeOverlay*>(overlay->getChildByID("chat-notice-overlay"_spr))) {
        return existing;
    }

    auto node = NoticeOverlay::create();
    overlay->addChild(node);
    return node;
}

class $modify(ChatNoticeMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        getNoticeOverlay();
        return true;
    }
};

class $modify(ChatNoticeLevelManager, GameLevelManager) {
    void onGetThreadsCompleted(std::string response, std::string tag) {
        GameLevelManager::onGetThreadsCompleted(response, tag);
        if (auto overlay = getNoticeOverlay()) {
            overlay->handleThreadsResponse(response);
        }
    }

    void onGetNotificationsCompleted(std::string response, std::string tag) {
        GameLevelManager::onGetNotificationsCompleted(response, tag);
        if (auto overlay = getNoticeOverlay()) {
            overlay->handleNotificationsResponse(response);
        }
    }
};
