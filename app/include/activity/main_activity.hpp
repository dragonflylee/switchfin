/*
    Copyright 2020-2021 natinusala

    Licensed under the Apache License, Version 2.0 (the "License");
    you may not use this file except in compliance with the License.
    You may obtain a copy of the License at

        http://www.apache.org/licenses/LICENSE-2.0

    Unless required by applicable law or agreed to in writing, software
    distributed under the License is distributed on an "AS IS" BASIS,
    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
    See the License for the specific language governing permissions and
    limitations under the License.
*/

#pragma once

#include <borealis.hpp>
#include <api/websocket.hpp>
#include <utils/event.hpp>

class MusicView;

class MainActivity : public brls::Activity {
public:
    // Declare that the content of this activity is the given XML file
    CONTENT_FROM_XML_RES("activity/main.xml");

    MainActivity();
    ~MainActivity() override;

    void onContentAvailable() override;

private:
    BRLS_BIND(brls::AppletFrame, frame, "main/frame");

    MusicView* musicView = nullptr;
    MusicEventType::Subscription musicSubscribeID;

    std::unique_ptr<websocket> ws;
};
