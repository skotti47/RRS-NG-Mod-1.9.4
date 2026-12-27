#include "Logger.h"
#include "NgNyCabGarland.h"
#include "MyGui.h"
#include "NgHudLayout.h"
#include <cmath>
#include <algorithm>
#include <QFileInfo>
#include <QCoreApplication>

#include "filesystem.h"
#include "datetime.h"

#include "NewSkybox.h"
// #include "Skybox.h"
#include "Sun.h"
#include "UpdateStatisticsHandler.h"
#include "UpdateControlToServerHandler.h"
#include "VehiclesHandler.h"
#include "UpdateViewerHandler.h"
#include "StationsHandler.h"
#include "TrainLabelsHandler.h"
#include <tcp-client.h>

#include <vsg/io/Options.h>
#include <vsg/maths/common.h>
#include <vsg/maths/vec3.h>
#include <vsg/maths/mat4.h>
#include <vsg/maths/transform.h>
#include <vsg/vk/Context.h>
#include <vsg/vk/CommandBuffer.h>
#include <vsg/app/Viewer.h>
#include <vsgImGui/imgui.h>

#define IMGUI_ENABLE_STD_STRING

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
MyGui::MyGui(vsg::ref_ptr<GUIParams> in_params, [[maybe_unused]] vsg::ref_ptr<vsg::Options> options)
    : params(in_params)
{
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();

    FileSystem &fs = FileSystem::getInstance();

    static ImVector<ImWchar> ngHudGlyphRanges;
    ImFontGlyphRangesBuilder rangeBuilder;
    rangeBuilder.AddRanges(io.Fonts->GetGlyphRangesCyrillic());
    static const ImWchar extraRanges[]={0x2000,0x206F,0};
    rangeBuilder.AddRanges(extraRanges);rangeBuilder.BuildRanges(&ngHudGlyphRanges);
    std::string font_path = fs.getFontsDir() + fs.separator() + "JetBrainsMono-Regular.ttf";

    io.Fonts->AddFontFromFileTTF(font_path.c_str(),
                                 font_size,
                                 NULL,
                                 ngHudGlyphRanges.Data);

    // RRS NG: presentation only, all server/control behaviour remains stock.
    static const std::string ng_ini = (QCoreApplication::applicationDirPath()+"/imgui.ini").toUtf8().constData();
    io.IniFilename = ng_ini.c_str();
#ifdef _WIN32
    const QString ui_font_path = qEnvironmentVariable("WINDIR") + "/Fonts/segoeui.ttf";
    if (QFileInfo::exists(ui_font_path))
        ng_ui_font = io.Fonts->AddFontFromFileTTF(ui_font_path.toUtf8().constData(), 19.0f, nullptr, ngHudGlyphRanges.Data);
    const QString ui_bold_path=qEnvironmentVariable("WINDIR")+"/Fonts/segoeuib.ttf";
    if(QFileInfo::exists(ui_bold_path))ng_ui_bold_font=io.Fonts->AddFontFromFileTTF(ui_bold_path.toUtf8().constData(),19.0f,nullptr,ngHudGlyphRanges.Data);
#endif
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding=5.0f; style.FrameRounding=3.0f; style.PopupRounding=5.0f;
    style.ScrollbarRounding=3.0f; style.GrabRounding=3.0f;
    style.WindowBorderSize=1.0f; style.FrameBorderSize=0.0f;
    const ImVec4 bg(0.071f,0.078f,0.086f,0.92f),surface(0.137f,0.157f,0.176f,1.0f);
    const ImVec4 line(0.235f,0.259f,0.282f,1.0f),hover(0.220f,0.247f,0.275f,1.0f);
    const ImVec4 gold(1.0f,0.769f,0.0f,1.0f),gold_dark(0.36f,0.28f,0.055f,1.0f);
    const ImVec4 text(0.94f,0.95f,0.96f,1.0f),muted(0.59f,0.64f,0.69f,1.0f);
    style.Colors[ImGuiCol_Text]=text; style.Colors[ImGuiCol_TextDisabled]=muted;
    style.Colors[ImGuiCol_WindowBg]=bg; style.Colors[ImGuiCol_ChildBg]=bg; style.Colors[ImGuiCol_PopupBg]=bg;
    style.Colors[ImGuiCol_Border]=line; style.Colors[ImGuiCol_TitleBg]=surface; style.Colors[ImGuiCol_TitleBgActive]=surface;
    style.Colors[ImGuiCol_TitleBgCollapsed]=surface; style.Colors[ImGuiCol_FrameBg]=surface;
    style.Colors[ImGuiCol_FrameBgHovered]=hover; style.Colors[ImGuiCol_FrameBgActive]=gold_dark;
    style.Colors[ImGuiCol_Button]=surface; style.Colors[ImGuiCol_ButtonHovered]=hover; style.Colors[ImGuiCol_ButtonActive]=gold_dark;
    style.Colors[ImGuiCol_Header]=gold_dark; style.Colors[ImGuiCol_HeaderHovered]=hover; style.Colors[ImGuiCol_HeaderActive]=gold_dark;
    style.Colors[ImGuiCol_CheckMark]=gold; style.Colors[ImGuiCol_SliderGrab]=gold; style.Colors[ImGuiCol_SliderGrabActive]=gold;
    style.Colors[ImGuiCol_Separator]=line; style.Colors[ImGuiCol_ScrollbarBg]=bg; style.Colors[ImGuiCol_ScrollbarGrab]=line;
    style.Colors[ImGuiCol_ScrollbarGrabHovered]=muted; style.Colors[ImGuiCol_ScrollbarGrabActive]=gold;
    params->hud_background=ImVec4(0.0f,0.0f,0.0f,0.966f); params->hud_text=text; params->hud_button_off=ImVec4(0.025f,0.028f,0.032f,0.88f);
    params->hud_button_on=ImVec4(0.09f,0.065f,0.008f,0.92f); params->hud_button_hovered=hover;
    params->hud_button_inactive=ImVec4(0.10f,0.12f,0.13f,0.90f); params->hud_button_inactive_text=muted;
    params->hud_current_train=gold; params->hud_controlled_train=ImVec4(0.38f,0.85f,0.55f,1.0f);
    params->hud_train_profile_grid=ImVec4(0.30f,0.34f,0.38f,0.55f);
    params->hud_train_profile_grid_label=ImVec4(0.72f,0.76f,0.78f,1.0f); params->hud_train_profile_baseline=line;
    params->hud_train_profile_curve=ImVec4(0.80f,0.84f,0.85f,1.0f);
    params->hud_train_profile_current=ImVec4(0.86f,0.74f,0.51f,1.0f); params->hud_train_profile_station_text=ImVec4(0.85f,0.88f,0.90f,1.0f);
    // Preserve all signal aspects, warnings and speed-limit colours.
    //io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    _trains_list_params.vehicles_handler = params->vehicles_handler;
    _trains_list_params.viewer_handler = params->viewer_handler;
    _trains_list_params.tcp_client = params->tcp_client;
    _trains_list_params.hud_background = params->hud_background;
    _trains_list_params.hud_text = params->hud_text;
    _trains_list_params.hud_current_train = params->hud_current_train;
    _trains_list_params.hud_controlled_train = params->hud_controlled_train;
    _trains_list_widget = new TrainsListWidget(&_trains_list_params);

    _train_profile_params.vehicles_handler = params->vehicles_handler;
    _train_profile_params.traffic_lights_handler = params->traffic_lights_handler;
    _train_profile_params.backward_m = static_cast<float>(params->train_profile_backward);
    _train_profile_params.forward_m = static_cast<float>(params->train_profile_forward);
    _train_profile_params.hud_background = params->hud_background;
    _train_profile_params.hud_train_profile_grid = params->hud_train_profile_grid;
    _train_profile_params.hud_train_profile_grid_label = params->hud_train_profile_grid_label;
    _train_profile_params.hud_train_profile_baseline = params->hud_train_profile_baseline;
    _train_profile_params.hud_train_profile_curve = params->hud_train_profile_curve;
    _train_profile_params.hud_train_profile_uncontrolled = params->hud_train_profile_uncontrolled;
    _train_profile_params.hud_train_profile_current = params->hud_train_profile_current;
    _train_profile_params.hud_train_profile_controlled = params->hud_train_profile_controlled;
    _train_profile_params.hud_train_profile_station_text = params->hud_train_profile_station_text;
    _train_profile_params.hud_train_profile_signal_body = params->hud_train_profile_signal_body;
    _train_profile_params.hud_train_profile_signal_letter = params->hud_train_profile_signal_letter;
    _train_profile_params.hud_train_profile_speed_limit_border = params->hud_train_profile_speed_limit_border;
    _train_profile_params.hud_train_profile_speed_limit_fill = params->hud_train_profile_speed_limit_fill;
    _train_profile_params.hud_train_profile_speed_limit_text = params->hud_train_profile_speed_limit_text;
    _train_profile_params.hud_train_profile_speed_limit_bg = params->hud_train_profile_speed_limit_bg;
    _train_profile_widget = new TrainProfileHintWidget(&_train_profile_params);
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::compile([[maybe_unused]] vsg::Context& context)
{
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::record([[maybe_unused]] vsg::CommandBuffer& cb) const
{
    // Статус вьювера
    if (!params->status.isEmpty())
    {
        showStatus();
    }

    // Подтверждение выхода по Esc
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) && !params->prev_Esc)
    {
        params->is_show_quit_dialog = !params->is_show_quit_dialog;
    }
    params->prev_Esc = ImGui::IsKeyPressed(ImGuiKey_Escape);

    if (params->is_show_quit_dialog)
    {
        showQuitDialog();
    }

    params->is_show_HUD=params->hud_show_profile||params->hud_show_timetable||params->hud_show_trains_list||params->hud_show_weather;
    if(params->is_show_statistics)showStatistics();
    if(params->is_show_settings)showSettings();
    if(params->is_show_trane_rename_dialog)showTrainRenameDialog();
    if(params->is_show_HUD)showHUD();

    if (params->vehicles_handler)
    {
        params->speed_factor = params->vehicles_handler->getSpeedFactor();
        params->sim_time = params->vehicles_handler->getDateTime();
        if (params->sim_time && params->use_server_time)
        {
            params->year = params->sim_time->date.year();
            params->month = params->sim_time->date.month();
            params->day = params->sim_time->date.day();
            params->hour = params->sim_time->time.hour();
            params->minute = params->sim_time->time.minute();
            params->sec = params->sim_time->time.sec();
            params->msec = params->sim_time->time.msec();
        }
        else
        {
            check_date_time();
        }

        // Строка нажмите Enter для управления
        if (params->vehicles_handler)
        {
            params->is_no_controlled =
                            (params->vehicles_handler->getCurrentVehicleIndex() !=
                            params->vehicles_handler->getControlledVehicleIndex());

            VehicleExterior* cur_vehicle = params->vehicles_handler->getCurrentVehicle();
            params->is_no_cabine_control = ((cur_vehicle != nullptr) &&
                                            (cur_vehicle->controlled_cabine_idx != cur_vehicle->current_cabine_idx));
        }
    }
    else
    {
        params->prev_F9 = false;
        params->is_show_debug_msg = false;
        params->is_no_controlled = false;

        check_date_time();
    }

    simulator_time_t datetime({static_cast<int16_t>(params->year), static_cast<uint8_t>(params->month), static_cast<uint8_t>(params->day)},
                              {static_cast<uint8_t>(params->hour), static_cast<uint8_t>(params->minute), static_cast<uint8_t>(params->sec), static_cast<uint8_t>(params->msec)});

    if (params->sun)
    {
        params->sun->update(datetime, 3.0, params->latitude, params->longitude);
    }

    if (params->new_skybox)
    {
        params->new_skybox->set_date_time(datetime);
        if (params->sun)
        {
            params->new_skybox->set_sun_direction(params->sun->azimuth_deg,
                                                  params->sun->altitude_deg);
        }
    }

    if (params->is_show_debug_msg)
    {
        showDebugMsg();
    }

    if (params->is_no_controlled)
    {
        showNoControlled();
    }

    if (params->is_no_cabine_control && !params->is_no_controlled)
    {
        showNoCabineControl();
    }

    if (params->speed_factor == 0)
    {
        showPauseState();
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showStatus() const
{
    int w = 400;
    int h = 150;

    ImGui::SetNextWindowSize(ImVec2(w, h));

    ImGuiIO &io = ImGui::GetIO();

    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowPos(ImVec2( (content_size.x - w) / 2, (content_size.y - h) / 2));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Загрузка... Пожалуйста, подождите...", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::Text(u8"%s", params->status.toStdString().c_str());
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showQuitDialog() const
{
    const float w=440.0f,h=154.0f;
    const ImVec2 display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(w,h));
    ImGui::SetNextWindowPos(ImVec2((display.x-w)*0.5f,(display.y-h)*0.5f));
    const ImGuiWindowFlags flags=ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoMove;
    ImGui::Begin("##rrs_ng_exit",nullptr,flags);
    if(ng_ui_font) ImGui::PushFont(ng_ui_font);
    const char* heading=u8"Завершить поездку?";
    ImGui::SetCursorPos(ImVec2((w-ImGui::CalcTextSize(heading).x)*0.5f,22.0f));
    ImGui::TextUnformatted(heading);
    const char* sub=u8"Вы сможете начать новую поездку в лаунчере.";
    ImGui::SetCursorPos(ImVec2((w-ImGui::CalcTextSize(sub).x)*0.5f,52.0f));
    ImGui::TextColored(ImVec4(0.59f,0.64f,0.69f,1.0f),"%s",sub);
    ImGui::SetCursorPos(ImVec2(48.0f,95.0f));
    ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(1.0f,0.769f,0.0f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(1.0f,0.85f,0.20f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(0.86f,0.65f,0.0f,1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(0.071f,0.078f,0.086f,1.0f));
    const bool quit_now=ImGui::Button(u8"Выйти",ImVec2(166.0f,39.0f));
    ImGui::PopStyleColor(4);
    ImGui::SetCursorPos(ImVec2(226.0f,95.0f));
    if(ImGui::Button(u8"Продолжить",ImVec2(166.0f,39.0f))) params->is_show_quit_dialog=false;
    if(ng_ui_font) ImGui::PopFont();
    ImGui::End();
    if(quit_now){vsg::ref_ptr<vsg::Viewer> active_viewer=params->viewer;if(active_viewer)active_viewer->close();}
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showStatistics() const
{
    QString text = QString("Device: %1 ").arg(params->physicalDeviceName);
    text += QString("FPS:%1 (lowest:%2)")
                    .arg(params->statistics_handler->getAverageFPS(), 6, 'f', 1)
                    .arg(params->statistics_handler->getLowestFPS(), 6, 'f', 1);

    ImVec2 text_size = ImGui::CalcTextSize(text.toStdString().c_str());

    ImGuiIO &io = ImGui::GetIO();
    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowPos(ImVec2(std::max(0.f,content_size.x-text_size.x-20.f),std::max(0.f,content_size.y-text_size.y-20.f)));
    ImGui::SetNextWindowSize(ImVec2(text_size.x + 20, text_size.y + 20));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Статистика", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Text, params->hud_text);
    ImGui::Text(u8"%s", text.toStdString().c_str());
    ImGui::PopStyleColor();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showSettings() const
{
    ImGui::SetNextWindowSize(ImVec2(520,540),ImGuiCond_FirstUseEver);
    ImGui::Begin(u8"Настройки отображения · Shift+F10", &params->is_show_settings);

    if (params->sim_time)
    {
        ImGui::RadioButton("Время сервера: ", &(params->use_server_time), 1);
        ImGui::SameLine();
        std::string text_server_datetime = params->sim_time->getString(false).toStdString();
        ImGui::Text(u8"%s", text_server_datetime.c_str());
    }
    else
    {
        ImGui::RadioButton("Время сервера: недоступно", false);
    }

    ImGui::RadioButton("Задать время вручную:", &(params->use_server_time), 0);

    ImGuiInputTextFlags flags = params->use_server_time ? ImGuiInputTextFlags_ReadOnly : 0;
    ImGui::PushItemWidth((ImGui::CalcItemWidth() - 2 * ImGui::GetStyle().ItemSpacing.x) / 3);
    constexpr int16_t one = 1;

    ImGui::InputScalar("year", ImGuiDataType_S16, &params->year, &one, NULL, NULL, flags);
    ImGui::SameLine();
    ImGui::InputScalar("month ", ImGuiDataType_S16, &params->month, &one, NULL, NULL, flags);
    ImGui::SameLine();
    ImGui::InputScalar("day", ImGuiDataType_S16, &params->day, &one, NULL, NULL, flags);

    ImGui::InputScalar("hour", ImGuiDataType_S16, &params->hour, &one, NULL, NULL, flags);
    ImGui::SameLine();
    ImGui::InputScalar("minute", ImGuiDataType_S16, &params->minute, &one, NULL, NULL, flags);
    ImGui::SameLine();
    ImGui::InputScalar("sec", ImGuiDataType_S16, &params->sec, &one, NULL, NULL, flags);

    ImGui::PopItemWidth();

    static int day_seconds;
    day_seconds = params->hour * 3600 + params->minute * 60 + params->sec;
    if (ImGui::SliderInt("Day seconds", &day_seconds, 0, 86399))
    {
        params->hour = day_seconds / 3600;
        params->minute = (day_seconds - params->hour * 3600) / 60;
        params->sec = day_seconds % 60;
    }

    if (ImGui::CollapsingHeader("Sun parameters"))
    {
        ImGui::ColorEdit3("Ambient color", params->sun->ambient->color.data());
        ImGui::Checkbox("Set ambient intensity manually", &(params->sun->use_gui_ambient_intensity));
        if (params->sun->use_gui_ambient_intensity)
        {
            ImGui::SliderFloat("Ambient intensity", &(params->sun->ambient->intensity), 0.0f, 1.0f, "%.3f");
        }
        else
        {
            ImGui::Text("Ambient intensity: %.3f", params->sun->ambient->intensity);
        }

        ImGui::ColorEdit3("color", params->sun->sun->color.data());
        ImGui::Checkbox("Set sun intensity manually", &(params->sun->use_gui_sun_intensity));
        if (params->sun->use_gui_sun_intensity)
        {
            ImGui::SliderFloat("Sun intensity", &(params->sun->sun->intensity), 0.0f, 10.0f, "%.3f");
        }
        else
        {
            ImGui::Text("Sun intensity: %.3f", params->sun->sun->intensity);
        }

        ImGui::Checkbox("Set sun direction manually", &(params->sun->use_gui_sun_direction));
        if (params->sun->use_gui_sun_direction)
        {
            ImGui::SliderFloat("Sun azimuth", &(params->sun->azimuth_deg), 0.0f, 360.0f, "%.3f");
            ImGui::SliderFloat("Sun altitude", &(params->sun->altitude_deg), -90.0f, 90.0f, "%.3f");
        }
        else
        {
            ImGui::Text("Sun azimuth: %.3f", params->sun->azimuth_deg);
            ImGui::Text("Sun altitude: %.3f", params->sun->altitude_deg);
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted(u8"Оборудование и звук");
    {int m=int(ngny::mode());const char* modes[]={u8"Постоянное свечение",u8"Плавное дыхание",u8"Попеременные группы",u8"Бегущая мягкая волна",u8"Медленное общее мигание",u8"Выключено"};if(ImGui::Combo(u8"Новогодние гирлянды в кабине (Ctrl+Shift+G)",&m,modes,6)){ngny::setMode(ngny::Mode(m));LOG_INFO("NG NY cab garlands mode: %s (local viewer session)",ngny::modeName(ngny::mode()));}int bright=ngny::ambientBrightness();if(ImGui::SliderInt(u8"Подсветка кабины от гирлянд",&bright,0,100,"%d%%"))ngny::setAmbientBrightness(bright);ImGui::TextDisabled(u8"0%: лампочки светятся, но не освещают поверхности. Только декор ny-lights.");}
        if(params->ngTemWipersAvailable){
            ImGui::Checkbox(u8"Передние дворники ТЭМ15 (кабина 1)",&params->ngTemWipersFront);
            ImGui::Checkbox(u8"Задние дворники ТЭМ15 (кабина 2)",&params->ngTemWipersRear);
        }else if(params->ngGlassWiperAvailable)ImGui::Checkbox(u8"Стеклоочистители NG",&params->ngGlassWipers);
        if(params->ngTepHeatAvailable){
            auto& heating=params->ngTepHeatCab==0?params->ngTepHeatFront:params->ngTepHeatRear;
            ImGui::Checkbox(u8"Обдув лобового стекла ТЭП70 (NG)",&heating);
            if(heating&&!params->ngTepHeatPowered)ImGui::TextDisabled(u8"Обогрев: ожидается работающий дизель / зима");
        }
        if(params->ng_weather>=4 && params->ngRoofExposure<0.95f)ImGui::TextDisabled(u8"Кабина под укрытием");
        if(params->viewer_handler)
        {
            bool enabled=params->viewer_handler->speedFocusEnabled();
            if(ImGui::Checkbox(u8"Сужение обзора в движении",&enabled))
                params->viewer_handler->setSpeedFocusEnabled(enabled);
            const auto view=params->viewer_handler->speedFocusInfo();
            if(view.cabin && view.validSpeed){
                ImGui::TextDisabled(u8"Скорость: %.1f км/ч",view.kmh);
                ImGui::TextDisabled(u8"Вертикальный обзор: %.1f° → %.1f°",view.baseFov,view.effectiveFov);
            }else if(view.cabin){
                ImGui::TextDisabled(u8"Скорость: нет данных / пауза");
            }else{
                ImGui::TextDisabled(u8"Только из кабины");
            }
        }
        ImGui::Spacing();
        ImGui::TextUnformatted(u8"Громкость погоды");
        ImGui::SetNextItemWidth(-1);
        ImGui::SliderInt("##ng_weather_volume",&params->ngWeatherVolume,0,100,"%d%%");
        if(params->ngWeatherAudioDucked)ImGui::TextDisabled(u8"Приоритет сигнала кабины");
        ImGui::Spacing();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showDebugMsg() const
{
    QString debugMsg = params->vehicles_handler->getDebugMessage();
    if(params->viewer_handler){
        const auto f=params->viewer_handler->speedFocusInfo();
        if(f.cabin && f.validSpeed)
            debugMsg+=QString(u8"\nNG FOV: %1 км/ч | %2° -> %3° | %4")
                .arg(f.kmh,0,'f',1).arg(f.baseFov,0,'f',1).arg(f.effectiveFov,0,'f',1)
                .arg(f.enabled?QString(u8"вкл."):QString(u8"выкл."));
    }
    QStringList lines = debugMsg.split('\n');
    float h = font_size * (lines.count() + 1);

    ImGuiIO &io = ImGui::GetIO();
    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowSize(ImVec2(content_size.x, h));
    ImGui::SetNextWindowPos(ImVec2(0, content_size.y - h));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Консоль отладки", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::Text(u8"%s", debugMsg.toStdString().c_str());
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showNoControlled() const
{
    const char *text = "Нажмите Enter для управления данной ПЕ";
    ImVec2 text_size = ImGui::CalcTextSize(text);

    ImGui::SetNextWindowPos(ImVec2(std::max(0.0f,(ImGui::GetIO().DisplaySize.x-text_size.x-20.0f)*.5f),std::max(0.0f,ImGui::GetIO().DisplaySize.y-text_size.y-20.0f)));
    ImGui::SetNextWindowSize(ImVec2(text_size.x + 20, text_size.y + 20));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Состояние управления ПЕ", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Text, params->hud_warning_text);
    ImGui::Text(u8"%s", text);
    ImGui::PopStyleColor();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showNoCabineControl() const
{
    VehicleExterior* cur = params->vehicles_handler
                           ? params->vehicles_handler->getCurrentVehicle()
                           : nullptr;
    if (!cur) return;

    std::string msg = QString("Нажмите Enter для управления из кабины %1")
                            .arg(cur->current_cabine_idx + 1)
                            .toStdString();
    const char *text = msg.c_str();
    ImVec2 text_size = ImGui::CalcTextSize(text);

    ImGui::SetNextWindowPos(ImVec2(std::max(0.0f,(ImGui::GetIO().DisplaySize.x-text_size.x-20.0f)*.5f),std::max(0.0f,ImGui::GetIO().DisplaySize.y-text_size.y-20.0f)));
    ImGui::SetNextWindowSize(ImVec2(text_size.x + 20, text_size.y + 20));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Состояние управления кабиной", &open_ptr, window_flags);
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Text, params->hud_warning_text);
    ImGui::Text(u8"%s", text);
    ImGui::PopStyleColor();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showTrainRenameDialog() const
{
    static char train_name[256] = "";

    int w = 300;
    int h = 70;

    ImGui::SetNextWindowSize(ImVec2(w, h));

    ImGuiIO &io = ImGui::GetIO();

    ImVec2 content_size = io.DisplaySize;

    ImGui::SetNextWindowPos(ImVec2( (content_size.x - w) / 2, (content_size.y - h) / 2));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;

    bool open_ptr = true;

    ImGui::Begin(u8"Задать имя поезда", &open_ptr, window_flags);

    float tw = 280;
    float offset_x = (w - tw) / 2.0f;

    ImGui::SetCursorPosX(offset_x);
    ImGui::SetNextItemWidth(tw);
    ImGui::SetKeyboardFocusHere();

    if (ImGui::InputText(u8"", train_name, sizeof(train_name)))
    {
        //params->is_show_trane_rename_dialog = false;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_Enter))
    {
        params->is_show_trane_rename_dialog = false;

        if (params->tcp_client != nullptr)
        {
            // Здесь отправим данные серверу
            params->tcp_client->sendNewTrainName(params->vehicles_handler->getCurrentTrainIndex(), QString(train_name));
        }
    }

    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showPauseState() const
{
    QString text = QString("ПAУЗА\nДля возобновления игры нажмите Pause");

    ImGuiIO &io = ImGui::GetIO();
    ImVec2 content_size = io.DisplaySize;

    // Предварительный расчёт габаритов текста для центрирования окна
    ImVec2 text_size = ImGui::CalcTextSize(text.toStdString().c_str());

    // Центрируем окно по середине экрана
    ImGui::SetNextWindowPos(ImVec2(
        (content_size.x - text_size.x) * 0.5f,
        (content_size.y - text_size.y) * 0.5f
        ));
    ImGui::SetNextWindowSize(ImVec2(text_size.x + 20, text_size.y + 20));

    ImGuiWindowFlags window_flags = 0;
    window_flags |= ImGuiWindowFlags_NoTitleBar;
    window_flags |= ImGuiWindowFlags_NoResize;
    window_flags |= ImGuiWindowFlags_NoCollapse;
    window_flags |= ImGuiWindowFlags_NoInputs;

    bool open_ptr = true;

    // Полупрозрачный фон для лучшей читаемости
    ImGui::PushStyleColor(ImGuiCol_WindowBg, params->hud_background);
    ImGui::Begin(u8"Пауза", &open_ptr, window_flags);
    ImGui::PopStyleColor();

    // Красный цвет текста
    ImGui::PushStyleColor(ImGuiCol_Text, params->hud_warning_text);

    // Построчное центрирование текста
    QStringList lines = text.split('\n');
    for (const QString &line : lines)
    {
        QByteArray line_utf8 = line.toUtf8();
        ImVec2 line_size = ImGui::CalcTextSize(line_utf8.constData());
        float cursor_x = (ImGui::GetWindowWidth() - line_size.x) * 0.5f;
        ImGui::SetCursorPosX(cursor_x);
        ImGui::Text("%s", line_utf8.constData());
    }

    ImGui::PopStyleColor();
    ImGui::End();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::showHUD() const
{
    if(ng_ui_font)ImGui::PushFont(ng_ui_font);
    _train_profile_params.vehicles_handler=params->vehicles_handler;
    _train_profile_params.traffic_lights_handler=params->traffic_lights_handler;
    const float top=params->hud_show_profile?nghud::profileHeight(ImGui::GetIO().DisplaySize.y):0.f;
    if(_train_profile_widget&&params->hud_show_profile)
        _train_profile_widget->show(0.f,top,0.f,0.f);
    if(params->hud_show_timetable)showTimetable();
    _trains_list_params.vehicles_handler=params->vehicles_handler;
    _trains_list_params.viewer_handler=params->viewer_handler;
    _trains_list_params.tcp_client=params->tcp_client;
    _trains_list_params.top_y=top+4.f;
    if(_trains_list_widget&&params->hud_show_trains_list)_trains_list_widget->show();
    if(params->hud_show_weather)showWeather();
    if(ng_ui_font)ImGui::PopFont();
}

void MyGui::showWeather() const
{
    const ImVec2 display=ImGui::GetIO().DisplaySize;
    const float top=params->hud_show_profile?nghud::profileHeight(display.y)+4.f:4.f;
    const float width=std::min(350.f,display.x*.45f);
    const bool synced=params->ngOnlineWeather||params->ngSyncConfigured;
    const int season=std::clamp(params->ngEffectiveSeason,1,4);
    static const char* seasons[]={u8"По дате",u8"Весна",u8"Лето",u8"Осень",u8"Зима"};
    static const char* rain[]={u8"Штатное небо",u8"Ясно",u8"Переменная облачность",u8"Пасмурно",u8"Буря",u8"Слабый дождь",u8"Умеренный дождь",u8"Сильный дождь",u8"Слабый ливень",u8"Сильный ливень",u8"Слабая гроза",u8"Умеренная гроза",u8"Сильная гроза",u8"Густой туман"};
    static const char* snow[]={u8"Штатное небо",u8"Ясно",u8"Переменная облачность",u8"Пасмурно",u8"Метель",u8"Лёгкий снег",u8"Умеренный снег",u8"Сильный снег",u8"Слабый заряд снега",u8"Сильный снегопад",u8"Слабая метель",u8"Умеренная метель",u8"Сильная метель",u8"Густой туман"};
    const char*const* names=season==4?snow:rain;
    ImGui::SetNextWindowPos(ImVec2(display.x-width-4.f,top));
    ImGui::SetNextWindowSize(ImVec2(width,0.f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(width,0.f),ImVec2(width,std::max(100.f,display.y-top-12.f)));
    ImGui::PushStyleColor(ImGuiCol_WindowBg,params->hud_background);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,2.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(11.f,8.f));
    ImGui::Begin(u8"Погода · F10",&params->hud_show_weather,ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::Text(u8"Сезон: %s",seasons[season]);
    ImGui::TextDisabled(u8"Установлен при запуске сессии");
    if(synced)ImGui::TextColored(ImVec4(.86f,.74f,.51f,1.f),"%s",params->ngSyncConnected?u8"Погода от ДСП":u8"Погода управляется сервером");
    ImGui::Separator();
    if(synced)ImGui::BeginDisabled();
    ImGui::SetNextItemWidth(-1);
    const int weather=std::clamp(params->ng_weather,0,13);
    if(ImGui::BeginCombo("##ng_weather",names[weather],ImGuiComboFlags_HeightLargest)){
        for(int id:nghud::weatherOrder){
            if(id==1){ImGui::SeparatorText(u8"Небо и видимость");}
            if(id==5){ImGui::SeparatorText(season==4?u8"Снег":u8"Осадки");}
            if(id==10){ImGui::SeparatorText(season==4?u8"Метель":u8"Гроза и буря");}
            if(ImGui::Selectable(names[id],weather==id))params->ng_weather=id;
            if(weather==id)ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::Checkbox(u8"Дымка",&params->ng_fog);
    if(synced)ImGui::EndDisabled();
    if(params->ngSyncConfigured&&!params->ngOnlineWeather)if(ImGui::Button(u8"Отключить синхронизацию"))params->ngSyncDisconnect=true;
    ImGui::End();ImGui::PopStyleVar(2);ImGui::PopStyleColor();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
static std::string hudFitText(QString text,float width)
{
    const QString suffix=QString::fromUtf8("…");
    std::string result=text.toUtf8().toStdString();
    if(ImGui::CalcTextSize(result.c_str()).x<=width)return result;
    while(!text.isEmpty()){
        text.chop(1);result=(text+suffix).toUtf8().toStdString();
        if(ImGui::CalcTextSize(result.c_str()).x<=width)return result;
    }
    return suffix.toStdString();
}

void MyGui::showTimetable() const
{
    const auto timetable=params->vehicles_handler?params->vehicles_handler->getTimetable():autopilot_timetable_t{};
    const auto display=ImGui::GetIO().DisplaySize;
    const float top=params->hud_show_profile?nghud::profileHeight(display.y)+4.f:4.f;
    const bool full=params->hud_timetable_full;
    const float width=std::min(full?700.f:620.f,display.x*(full?.66f:.62f));
    // Do not infer the current station from wall time: use the native current target index.
    std::vector<int> visible;
    const int start=std::clamp(timetable.start_station_idx,0,static_cast<int>(timetable.stations.size()));
    for(int i=start;i<static_cast<int>(timetable.stations.size());++i)
        if(timetable.stations[i].is_visible)visible.push_back(i);
    const auto stationIndices=nghud::stationWindow(visible,timetable.curr_station_idx);
    ImGui::SetNextWindowPos(ImVec2(4.f,top));
    ImGui::SetNextWindowSize(ImVec2(width,full?std::min(display.y*.44f,440.f):0.f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg,params->hud_background);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,2.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(9.f,7.f));
    ImGuiWindowFlags flags=ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings;
    if(!full)flags|=ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoScrollbar;
    ImGui::Begin(u8"##ng_timetable",&params->hud_show_timetable,flags);
    const std::string title=(timetable.train_name.isEmpty()?QString::fromUtf8("График поезда"):QString::fromUtf8("График поезда ")+timetable.train_name).toUtf8().toStdString();
    ImGui::TextUnformatted(title.c_str());
    const char* mode=full?u8"Свернуть · Shift+F8":u8"Полный · Shift+F8";
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(),width-ImGui::CalcTextSize(mode).x-22.f));
    if(ImGui::SmallButton(mode))params->hud_timetable_full=!full;
    ImGui::Separator();
    if(visible.empty())ImGui::TextDisabled(u8"Для выбранного поезда нет графика");
    else if(!full){
        const char* labels[]={u8"Предыдущая",u8"Текущая / цель",u8"Следующая"};
        if(ImGui::BeginTable("##ng_stations",3,ImGuiTableFlags_BordersInnerV|ImGuiTableFlags_SizingStretchSame)){
            ImGui::TableNextRow();
            for(int j=0;j<3;j++){
                ImGui::TableSetColumnIndex(j);
                const int ix=stationIndices[j];
                const bool current=j==1&&ix>=0;
                if(current){ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg,IM_COL32(232,181,54,255));ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(.015f,.012f,.008f,1.f));ImGui::PushStyleColor(ImGuiCol_TextDisabled,ImVec4(.11f,.08f,.025f,1.f));}
                ImGui::TextDisabled("%s",labels[j]);
                if(ix<0){ImGui::TextDisabled(u8"—");continue;}
                const auto& st=timetable.stations[ix];
                
                if(current&&ng_ui_bold_font)ImGui::PushFont(ng_ui_bold_font);
                auto name=hudFitText(st.name,ImGui::GetContentRegionAvail().x-3.f);
                ImGui::TextUnformatted(name.c_str());
                if(current&&ng_ui_bold_font)ImGui::PopFont();
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",st.name.toUtf8().constData());
                const auto plan=QString("%1 / %2").arg(st.arr_time,st.dep_time);
                ImGui::Text(u8"План %s",plan.toUtf8().constData());
                const auto fact=QString("%1 / %2").arg(st.fact_arr_time,st.fact_dep_time);
                if(st.arr_delay||st.dep_delay)ImGui::TextColored(current?ImVec4(.36f,.055f,.025f,1.f):ImVec4(.96f,.55f,.34f,1.f),u8"Факт %s",fact.toUtf8().constData());
                else ImGui::TextDisabled(u8"Факт %s",fact.toUtf8().constData());
                if(current)ImGui::PopStyleColor(2);
            }
            ImGui::EndTable();
        }
    }else{
        if(ImGui::BeginTable("##ng_full_timetable",5,ImGuiTableFlags_SizingStretchProp|ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_ScrollY,ImVec2(0,std::max(55.f,ImGui::GetContentRegionAvail().y-28.f)))){
            ImGui::TableSetupColumn(u8"Станция",ImGuiTableColumnFlags_WidthStretch,1.9f);
            ImGui::TableSetupColumn(u8"Приб.",ImGuiTableColumnFlags_WidthStretch,1.f);
            ImGui::TableSetupColumn(u8"Отпр.",ImGuiTableColumnFlags_WidthStretch,1.f);
            ImGui::TableSetupColumn(u8"Факт приб.",ImGuiTableColumnFlags_WidthStretch,1.f);
            ImGui::TableSetupColumn(u8"Факт отпр.",ImGuiTableColumnFlags_WidthStretch,1.f);
            ImGui::TableSetupScrollFreeze(0,1);ImGui::TableHeadersRow();
            for(int ix:visible){
                const auto& st=timetable.stations[ix];
                ImGui::TableNextRow();
                const bool current=ix==stationIndices[1];
                if(current){ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,IM_COL32(232,181,54,255));ImGui::PushStyleColor(ImGuiCol_Text,ImVec4(.015f,.012f,.008f,1.f));}
                ImGui::TableSetColumnIndex(0);if(current&&ng_ui_bold_font)ImGui::PushFont(ng_ui_bold_font);auto name=hudFitText(st.name,ImGui::GetContentRegionAvail().x);ImGui::TextUnformatted(name.c_str());if(current&&ng_ui_bold_font)ImGui::PopFont();
                if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",st.name.toUtf8().constData());
                const QString values[]={st.arr_time,st.dep_time,st.fact_arr_time,st.fact_dep_time};
                for(int j=0;j<4;j++){ImGui::TableSetColumnIndex(j+1);const bool delayed=(j==2&&st.arr_delay)||(j==3&&st.dep_delay);if(delayed)ImGui::TextColored(current?ImVec4(.36f,.055f,.025f,1.f):ImVec4(.96f,.55f,.34f,1.f),"%s",values[j].toUtf8().constData());else ImGui::TextUnformatted(values[j].toUtf8().constData());}
                if(current)ImGui::PopStyleColor();
            }
            ImGui::EndTable();
        }
    }
    if(!visible.empty()){
        ImGui::Separator();
        if(stationIndices[1]>=0&&std::isfinite(timetable.target_station_dist)){
            if(std::abs(timetable.target_station_dist)>=1000.)ImGui::TextDisabled(u8"До цели: %.1f км",timetable.target_station_dist/1000.);
            else ImGui::TextDisabled(u8"До цели: %.0f м",timetable.target_station_dist);
        } else ImGui::TextDisabled(u8"Нет текущей цели");
        if(params->sim_time){ImGui::SameLine();ImGui::TextDisabled(u8"Время %s",params->sim_time->time.getString().toUtf8().constData());}
    }
    ImGui::End();ImGui::PopStyleVar(2);ImGui::PopStyleColor();
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
void MyGui::check_date_time() const
{
    params->msec = 0;

    if (params->sec > 59)
    {
        ++params->minute;
        params->sec = 0;
    }
    else if (params->sec < 0)
    {
        --params->minute;
        params->sec = 59;
    }

    if (params->minute > 59)
    {
        ++params->hour;
        params->minute = 0;
    }
    else if (params->minute < 0)
    {
        --params->hour;
        params->minute = 59;
    }

    if (params->hour > 23)
    {
        ++params->day;
        params->hour = 0;
    }
    else if (params->hour < 0)
    {
        --params->day;
        params->hour = 23;
    }

    if (params->day > (server_date_t::isLeapYear(params->year) ?
                           days_in_month_leap[std::clamp(params->month, int16_t(1), int16_t(12)) - 1] :
                           days_in_month_nleap[std::clamp(params->month, int16_t(1), int16_t(12)) - 1]))
    {
        ++params->month;
        params->day = 1;
    }
    else if (params->day < 1)
    {
        --params->month;
        params->day = (server_date_t::isLeapYear(params->year) ?
                           days_in_month_leap[std::clamp(params->month, int16_t(1), int16_t(12)) - 1] :
                           days_in_month_nleap[std::clamp(params->month, int16_t(1), int16_t(12)) - 1]);
    }

    if (params->month > 12)
    {
        ++params->year;
        params->month = 1;
    }
    else if (params->month < 1)
    {
        --params->year;
        params->month = 12;
    }
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
float MyGui::hudTopOffset() const
{
    // Отступ постоянный: резервируем место под баннеры статуса управления и
    // статистику, даже если они сейчас не отображаются
    float top = 0.0f;

    const char *text_no_controlled = "Нажмите Enter для управления данной ПЕ";
    const float h_no_controlled = ImGui::CalcTextSize(text_no_controlled).y + 20.0f;
    if (h_no_controlled > top)
        top = h_no_controlled;

    if (params->vehicles_handler)
    {
        VehicleExterior* cur = params->vehicles_handler->getCurrentVehicle();
        if (cur)
        {
            std::string msg = QString("Нажмите Enter для управления из кабины %1")
                                  .arg(cur->current_cabine_idx + 1).toStdString();
            const float h_cabine = ImGui::CalcTextSize(msg.c_str()).y + 20.0f;
            if (h_cabine > top)
                top = h_cabine;
        }
    }

    if (params->statistics_handler)
    {
        QString text = QString("Device: %1 ").arg(params->physicalDeviceName);
        text += QString("FPS:%1 (lowest:%2)")
                    .arg(params->statistics_handler->getAverageFPS(), 6, 'f', 1)
                    .arg(params->statistics_handler->getLowestFPS(), 6, 'f', 1);
        const float h_statistics = ImGui::CalcTextSize(text.toStdString().c_str()).y + 20.0f;
        if (h_statistics > top)
            top = h_statistics;
    }

    return (top > 0.0f) ? top + 2.0f : 8.0f;
}
