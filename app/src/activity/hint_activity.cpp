//
// Created by fang on 2022/8/21.
//

#include "activity/hint_activity.hpp"
#include "view/gallery_view.hpp"
#include "api/analytics.hpp"
#include "utils/forwarder.hpp"

#if defined(__SWITCH__) && defined(BUILTIN_NSP)
#include <switch.h>
#endif

using namespace brls::literals;

#if defined(__SWITCH__) && defined(BUILTIN_NSP)
// 将安装错误分类映射为本地化提示；未知分类回退到通用文案。
static std::string getInstallErrorText(forwarder::Error error) {
    switch (error) {
        case forwarder::Error::MissingNsp: return "hints/install_missing_nsp"_i18n;
        case forwarder::Error::ParseFailed: return "hints/install_parse_failed"_i18n;
        case forwarder::Error::OpenStorage: return "hints/install_open_storage"_i18n;
        case forwarder::Error::WriteNca: return "hints/install_write_nca"_i18n;
        case forwarder::Error::ReadCnmt: return "hints/install_read_cnmt"_i18n;
        case forwarder::Error::MetaDb: return "hints/install_meta_db"_i18n;
        case forwarder::Error::AppRecord: return "hints/install_app_record"_i18n;
        case forwarder::Error::AmUnavailable: return "hints/install_am_unavailable"_i18n;
        default: return "hints/install_failed"_i18n;
    }
}
#endif

const std::string galleryItemInstallNSPXML = R"xml(
    <brls:Box
        width="100%"
        height="100%"
        axis="column"
        grow="1"
        wireframe="false"
        justifyContent="center"
        alignItems="center">

        <brls:Image
                maxWidth="90%"
                maxHeight="80%"
                image="@res/img/hint_app.png"
                id="gallery/image"/>
        <brls:Label
                focusable="true"
                positionType="absolute"
                positionBottom="12%"
                id="gallery/label"
                text="@i18n/main/hints/hint_nsp"
                fontSize="24"/>
        <brls:Label
                positionType="absolute"
                positionBottom="4%"
                id="gallery/label"
                text="@i18n/main/hints/hint4"
                fontSize="24"/>
    </brls:Box>
)xml";

class GalleryItemInstallNSP : public GalleryItem {
public:
    GalleryItemInstallNSP() {
        this->inflateFromXMLString(galleryItemInstallNSPXML);

        button->registerClickAction([](...) -> bool {
            auto dialog = new brls::Dialog("main/hints/hint_confirm"_i18n);
            dialog->addButton("hints/cancel"_i18n, []() {});
            dialog->addButton("hints/ok"_i18n, []() {
#if defined(__SWITCH__) && defined(BUILTIN_NSP)
                brls::Application::blockInputs();

                brls::async([]() {
                    // 安装到 SD 卡，图标显示在主屏幕
                    const auto result = forwarder::install(NcmStorageId_SdCard);
                    if (result.error != forwarder::Error::Ok)
                        brls::Logger::error("forwarder install failed: error={}, sys={:#x}",
                                            static_cast<int>(result.error), result.sys);

                    brls::sync([result]() {
                        brls::Application::unblockInputs();
                        if (result.error == forwarder::Error::Ok) {
                            // 安装成功：直接启动已安装的 forwarder
                            appletRequestLaunchApplication(result.title_id, nullptr);
                        } else {
                            auto errDialog = new brls::Dialog(getInstallErrorText(result.error));
                            errDialog->addButton("hints/ok"_i18n, []() {});
                            errDialog->open();
                        }
                    });
                });
#endif
            });
            dialog->open();
            return true;
        });

        button->addGestureRecognizer(new brls::TapGestureRecognizer(button));
    }

private:
    BRLS_BIND(brls::Label, button, "gallery/label");
};

HintActivity::HintActivity() {
    brls::Logger::debug("HintActivity: create");
    GA("tutorial_begin")
}

void HintActivity::onContentAvailable() {
    brls::Logger::debug("HintActivity: onContentAvailable");

#if defined(__SWITCH__) && defined(BUILTIN_NSP)
    gallery->setData({
        {"img/hint_game_1.png", "main/hints/hint1"_i18n},
        {"img/hint_game_2.png", "main/hints/hint2"_i18n},
        {"img/hint_hbmenu.png", "main/hints/hint3"_i18n},
    });
    gallery->addCustomView(new GalleryItemInstallNSP());
#else
    gallery->setData({
        {"img/hint_game_1.png", "main/hints/hint1"_i18n},
        {"img/hint_game_2.png", "main/hints/hint2"_i18n},
        {"img/hint_hbmenu.png", "main/hints/hint3"_i18n},
        {"img/hint_app.png", "main/hints/hint4"_i18n},
    });
#endif
}

HintActivity::~HintActivity() {
    brls::Logger::debug("HintActivity: delete");
    GA("tutorial_complete")
}