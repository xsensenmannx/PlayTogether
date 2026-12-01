#include "backend.h"
#include "log.h"
#include "psn.h"

#include <unistd.h>

static void rp_log_console(const char *message)
{
    rp_log_write("app", "%s", message ? message : "");
}

RpBackend::RpBackend()
{
    memset(&log, 0, sizeof(log));
    memset(&session, 0, sizeof(session));
    memset(&opus, 0, sizeof(opus));
    session_initialized = false;
    session_started = false;
    opus_ready = false;
    remote_thread_running = false;
    start_failed_flag = false;
    holepunch = 0;
    start_error_text[0] = 0;
    audio = 0;
    memset(&host, 0, sizeof(host));
    memset(&settings, 0, sizeof(settings));
    login_pin_needed = false;
    quit_flag = false;
    status_text[0] = 0;
    quit_reason_text[0] = 0;
    host_label[0] = 0;
    host_addr[0] = 0;
    rumble_pad = -1;
    last_left = 0;
    last_right = 0;
    led_from_game = false;
    audio_channels = 2;
    chiaki_log_init(&log, CHIAKI_LOG_ERROR | CHIAKI_LOG_WARNING | CHIAKI_LOG_INFO,
                    log_callback, this);
}

RpBackend::~RpBackend()
{
    stop();
    if (opus_ready)
    {
        chiaki_opus_decoder_fini(&opus);
        opus_ready = false;
    }
}

void RpBackend::log_callback(ChiakiLogLevel level, const char *msg, void *user)
{
    (void)user;
    char prefix;
    switch (level)
    {
        case CHIAKI_LOG_ERROR: prefix = 'E'; break;
        case CHIAKI_LOG_WARNING: prefix = 'W'; break;
        case CHIAKI_LOG_INFO: prefix = 'I'; break;
        case CHIAKI_LOG_VERBOSE: prefix = 'V'; break;
        default: prefix = 'D'; break;
    }
    char tag[16];
    snprintf(tag, sizeof(tag), "chiaki %c", prefix);
    rp_log_write(tag, "%s", msg ? msg : "");
}

void RpBackend::set_status(const char *text)
{
    const char *value = text ? text : "";
    {
        std::lock_guard<std::mutex> guard(status_mutex);
        if (strcmp(status_text, value) == 0)
            return;
        rp_copy(status_text, sizeof(status_text), value);
    }
    if (value[0])
        rp_log_write("app", "status: %s", value);
}

void RpBackend::get_status(char *out, size_t size)
{
    std::lock_guard<std::mutex> guard(status_mutex);
    rp_copy(out, size, status_text);
}

const char *RpBackend::quit_reason()
{
    return quit_reason_text;
}

void RpBackend::clear_login_pin_request()
{
    login_pin_needed = false;
}

static bool rp_decode_account_id(const char *b64, uint8_t *out, size_t out_size)
{
    if (!b64 || !b64[0])
        return false;
    size_t size = out_size;
    if (chiaki_base64_decode(b64, strlen(b64), out, &size) != CHIAKI_ERR_SUCCESS)
        return false;
    return size == out_size;
}

void RpBackend::fill_connect_info(ChiakiConnectInfo *connect_info) const
{
    memset(connect_info, 0, sizeof(*connect_info));
    connect_info->ps5 = true;
    connect_info->host = host.address;
    memcpy(connect_info->regist_key, host.regist_key, sizeof(connect_info->regist_key));
    memcpy(connect_info->morning, host.morning, sizeof(connect_info->morning));
    chiaki_connect_video_profile_preset(&connect_info->video_profile,
                                        settings.width >= 1920 ? CHIAKI_VIDEO_RESOLUTION_PRESET_1080p
                                                               : CHIAKI_VIDEO_RESOLUTION_PRESET_720p,
                                        settings.fps >= 60 ? CHIAKI_VIDEO_FPS_PRESET_60
                                                           : CHIAKI_VIDEO_FPS_PRESET_30);
    connect_info->video_profile.bitrate = (unsigned)settings.bitrate_mbps * 1000000u;
    connect_info->video_profile.codec = CHIAKI_CODEC_H264;
    connect_info->video_profile_auto_downgrade = true;
    connect_info->enable_keyboard = false;
    connect_info->enable_dualsense = false;
    connect_info->audio_video_disabled = CHIAKI_NONE_DISABLED;
    connect_info->auto_regist = false;
    connect_info->holepunch_session = 0;
    connect_info->rudp_sock = 0;
    connect_info->packet_loss_max = 0.05;
    connect_info->enable_idr_on_fec_failure = true;
    rp_decode_account_id(settings.account_id_b64, connect_info->psn_account_id,
                         sizeof(connect_info->psn_account_id));
}

bool RpBackend::begin_session(ChiakiConnectInfo *connect_info, char *error, size_t error_size)
{
    ChiakiErrorCode rc = chiaki_session_init(&session, connect_info, &log);
    if (rc != CHIAKI_ERR_SUCCESS)
    {
        /* chiaki_session_init hat eine uebergebene Holepunch-Session bereits
         * freigegeben, auch wenn es selbst fehlschlaegt. */
        holepunch = 0;
        snprintf(error, error_size, "Session-Init: %s", chiaki_error_string(rc));
        return false;
    }
    session_initialized = true;
    chiaki_session_set_event_cb(&session, event_callback, this);
    chiaki_session_set_video_sample_cb(&session, video_callback, this);
    ChiakiAudioSink sink;
    memset(&sink, 0, sizeof(sink));
    chiaki_opus_decoder_get_sink(&opus, &sink);
    chiaki_session_set_audio_sink(&session, &sink);
    decoder.set_idr_callback(idr_callback, this);

    rc = chiaki_session_start(&session);
    if (rc != CHIAKI_ERR_SUCCESS)
    {
        snprintf(error, error_size, "Session-Start: %s", chiaki_error_string(rc));
        chiaki_session_fini(&session);
        session_initialized = false;
        holepunch = 0;
        return false;
    }
    session_started = true;
    return true;
}

bool RpBackend::setup_holepunch(ChiakiConnectInfo *connect_info, char *error, size_t error_size)
{
    char token[RP_PSN_TOKEN_MAX];
    char detail[192];
    if (!rp_psn_read_token(token, sizeof(token), detail, sizeof(detail)))
    {
        snprintf(error, error_size, "%s", detail);
        return false;
    }

    char refresh[RP_PSN_TOKEN_MAX];
    if (rp_psn_read_refresh_token(refresh, sizeof(refresh)))
    {
        if (!rp_psn_refresh_access_token(token, sizeof(token), refresh, sizeof(refresh),
                                         detail, sizeof(detail)))
            CHIAKI_LOGW(&log, "%s", detail);
    }

    uint8_t console_uid[32];
    if (!rp_psn_duid_from_hex(host.duid, console_uid))
    {
        snprintf(error, error_size,
                 "PSN-Console-ID in der Hostdatei ist ungueltig. PS5 erneut ueber PSN-Geraeteliste auswaehlen.");
        return false;
    }

    set_status("PSN: Holepunch-Session wird angelegt");
    ChiakiHolepunchSession hs = chiaki_holepunch_session_init(token, &log);
    if (!hs)
    {
        snprintf(error, error_size,
                 "PSN-Session-Init fehlgeschlagen. Token gueltig und mit chiaki-ng erzeugt?");
        return false;
    }
    holepunch = hs;

    /* UPnP ist optional. Auf der PS4 fehlt miniupnpc in diesem Build, der
     * Fehler ist daher normal; STUN und Port-Guessing bleiben aktiv. */
    ChiakiErrorCode rc = chiaki_holepunch_upnp_discover(hs);
    if (rc != CHIAKI_ERR_SUCCESS)
        CHIAKI_LOGW(&log, "UPnP nicht verfuegbar (%s), nutze STUN", chiaki_error_string(rc));

    set_status("PSN: Remote-Play-Session wird erzeugt");
    rc = chiaki_holepunch_session_create(hs);
    if (rc != CHIAKI_ERR_SUCCESS)
    {
        snprintf(error, error_size, "PSN-Session-Erzeugung: %s", chiaki_error_string(rc));
        goto fail;
    }

    set_status("PSN: NAT-Kandidaten werden vorbereitet");
    chiaki_holepunch_session_force_port_guessing(hs, true);
    rc = holepunch_session_create_offer(hs);
    if (rc != CHIAKI_ERR_SUCCESS)
    {
        snprintf(error, error_size, "PSN-Offer (Kontrolle): %s", chiaki_error_string(rc));
        goto fail;
    }

    set_status("PSN: PS5 wird gestartet");
    rc = chiaki_holepunch_session_start(hs, console_uid, CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5);
    if (rc != CHIAKI_ERR_SUCCESS)
    {
        snprintf(error, error_size, "PSN-Session-Start: %s", chiaki_error_string(rc));
        goto fail;
    }

    set_status("PSN: NAT-Holepunch (Kontrolle)");
    rc = chiaki_holepunch_session_punch_hole(hs, CHIAKI_HOLEPUNCH_PORT_TYPE_CTRL);
    if (rc != CHIAKI_ERR_SUCCESS)
    {
        snprintf(error, error_size, "PSN-Kontroll-Holepunch: %s", chiaki_error_string(rc));
        goto fail;
    }

    connect_info->holepunch_session = hs;
    return true;

fail:
    if (holepunch == hs)
        holepunch = 0;
    chiaki_holepunch_main_thread_cancel(hs, true);
    chiaki_holepunch_session_fini(hs);
    return false;
}

void *RpBackend::remote_thread_entry(void *arg)
{
    ((RpBackend *)arg)->remote_thread();
    return 0;
}

void RpBackend::remote_thread()
{
    char error[192];
    error[0] = 0;

    ChiakiConnectInfo connect_info;
    fill_connect_info(&connect_info);
    if (!connect_info.psn_account_id[0])
    {
        rp_copy(error, sizeof(error),
                "PSN-Account-ID fehlt. In den Einstellungen die Base64-Account-ID aus chiaki-ng eintragen.");
        goto fail;
    }

    if (!setup_holepunch(&connect_info, error, sizeof(error)))
        goto fail;

    set_status("PSN: Kontrollverbindung wird aufgebaut");
    if (!begin_session(&connect_info, error, sizeof(error)))
        goto fail;

    set_status("PSN: Stream wird ausgehandelt");
    return;

fail:
    set_start_error(error);
    set_status(error);
    start_failed_flag = true;
}

void RpBackend::set_start_error(const char *text)
{
    std::lock_guard<std::mutex> guard(start_error_mutex);
    rp_copy(start_error_text, sizeof(start_error_text), text ? text : "Unbekannter Fehler");
}

void RpBackend::get_start_error(char *out, size_t size)
{
    std::lock_guard<std::mutex> guard(start_error_mutex);
    rp_copy(out, size, start_error_text);
}

bool RpBackend::start(const RpHost &requested_host, const RpSettings &requested_settings,
                      RpAudio *requested_audio, char *error, size_t error_size)
{
    if (remote_thread_running || session_initialized || session_started)
        stop();

    host = requested_host;
    settings = requested_settings;
    audio = requested_audio;
    rp_copy(host_label, sizeof(host_label), host.name);
    rp_copy(host_addr, sizeof(host_addr), host.remote ? "PSN / Internet" : host.address);
    quit_flag = false;
    login_pin_needed = false;
    led_from_game = false;
    quit_reason_text[0] = 0;
    start_failed_flag = false;
    set_start_error("");
    set_status(host.remote ? "PSN-Verbindung wird aufgebaut" : "Verbindung wird aufgebaut");
    rp_log_write("app", "start: host=%s transport=%s address=%s",
                 host.name, host.remote ? "psn" : "lan", host.address);

    if (!host.valid || !host.address[0])
    {
        snprintf(error, error_size, "Host ist nicht registriert");
        return false;
    }
    if (host.remote && rp_strlen(host.duid) != 64)
    {
        snprintf(error, error_size,
                 "PSN ist fuer diesen Host nicht eingerichtet. Zuerst im LAN pairen, dann PSN-Geraet waehlen.");
        return false;
    }

    if (!audio)
    {
        snprintf(error, error_size, "Audioausgabe fehlt");
        return false;
    }

    if (!decoder.start(error, error_size))
    {
        return false;
    }

    char audio_error[192];
    if (!audio->start(settings.volume, audio_error, sizeof(audio_error)))
    {
        snprintf(error, error_size, "Audio: %s",
                 audio_error[0] ? audio_error : "Start fehlgeschlagen");
        decoder.stop();
        return false;
    }

    if (!opus_ready)
    {
        chiaki_opus_decoder_init(&opus, &log);
        chiaki_opus_decoder_set_cb(&opus, audio_settings_callback, audio_frame_callback, this);
        opus_ready = true;
    }

    if (host.remote)
    {
        if (!settings.account_id_b64[0])
        {
            snprintf(error, error_size,
                     "PSN-Account-ID fehlt. In den Einstellungen die Base64-ID aus chiaki-ng eintragen.");
            audio->stop();
            decoder.stop();
            return false;
        }

        holepunch = 0;
        start_failed_flag = false;
        set_start_error("");
        if (pthread_create(&remote_thread_handle, 0, remote_thread_entry, this) != 0)
        {
            snprintf(error, error_size, "PSN-Thread konnte nicht gestartet werden");
            audio->stop();
            decoder.stop();
            return false;
        }
        remote_thread_running = true;
        return true;
    }

    ChiakiConnectInfo connect_info;
    fill_connect_info(&connect_info);
    if (!begin_session(&connect_info, error, error_size))
    {
        audio->stop();
        decoder.stop();
        return false;
    }
    return true;
}

void RpBackend::stop()
{
    if (remote_thread_running)
    {
        /* Der Setup-Thread besitzt die Holepunch-Session, bis er fertig ist.
         * Ihn hier nicht parallel abbrechen: chiaki_session_fini bzw. der
         * Fehlerpfad räumt die Session auf. Ein Join wartet die Timeouts ab. */
        pthread_join(remote_thread_handle, 0);
        remote_thread_running = false;
        holepunch = 0;
    }

    if (session_started)
    {
        chiaki_session_stop(&session);
        chiaki_session_join(&session);
        session_started = false;
    }
    if (session_initialized)
    {
        chiaki_session_fini(&session);
        session_initialized = false;
    }
    decoder.stop();
    if (audio)
        audio->stop();
    if (rumble_pad >= 0)
    {
        OrbisPadVibeParam param;
        param.lgMotor = 0;
        param.smMotor = 0;
        scePadSetVibration(rumble_pad, &param);
        scePadResetLightBar(rumble_pad);
    }
    led_from_game = false;
    set_status("Getrennt");
}

void RpBackend::event_callback(ChiakiEvent *event, void *user)
{
    if (event)
        ((RpBackend *)user)->on_event(event);
}

bool RpBackend::video_callback(uint8_t *buf, size_t buf_size, int32_t frames_lost,
                               bool frame_recovered, void *user)
{
    (void)frames_lost;
    (void)frame_recovered;
    return ((RpBackend *)user)->decoder.push(buf, buf_size);
}

void RpBackend::audio_settings_callback(uint32_t channels, uint32_t rate, void *user)
{
    RpBackend *backend = (RpBackend *)user;
    backend->audio_channels = channels > 0 ? (int)channels : 2;
    char line[96];
    snprintf(line, sizeof(line), "Audio: %u Kanal(e), %u Hz", channels, rate);
    rp_log_console(line);
}

void RpBackend::audio_frame_callback(int16_t *buf, size_t samples_count, void *user)
{
    RpBackend *backend = (RpBackend *)user;
    if (backend->audio)
        backend->audio->push(buf, (int)samples_count, backend->audio_channels);
}

void RpBackend::idr_callback(void *user)
{
    RpBackend *backend = (RpBackend *)user;
    if (backend->session_started)
        chiaki_session_request_idr(&backend->session);
}

void RpBackend::on_event(ChiakiEvent *event)
{
    switch (event->type)
    {
        case CHIAKI_EVENT_CONNECTED:
            set_status("Verbunden, warte auf Videobild");
            break;
        case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
            login_pin_needed = true;
            set_status(event->login_pin_request.pin_incorrect
                           ? "PIN war falsch - bitte erneut eingeben"
                           : "PIN auf dem PS5-Bildschirm eingeben");
            break;
        case CHIAKI_EVENT_QUIT:
        {
            quit_flag = true;
            const char *reason = 0;
            switch (event->quit.reason)
            {
                case CHIAKI_QUIT_REASON_STOPPED:
                    reason = "Stream beendet";
                    break;
                case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE:
                    reason = "PS5 ist bereits von einem anderen Remote-Play-Client belegt";
                    break;
                case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_CRASH:
                    reason = "Die Remote-Play-Sitzung auf der PS5 ist abgestuerzt";
                    break;
                case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_VERSION_MISMATCH:
                    reason = "PS5-Firmware und Client-Protokoll passen nicht zusammen";
                    break;
                case CHIAKI_QUIT_REASON_CTRL_CONNECT_FAILED:
                case CHIAKI_QUIT_REASON_CTRL_CONNECTION_REFUSED:
                    reason = "Kontrollverbindung abgelehnt - Remote Play auf der PS5 pruefen";
                    break;
                case CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_DISCONNECTED:
                    reason = "Die PS5 hat die Streamverbindung getrennt";
                    break;
                case CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN:
                    reason = "Die PS5 wurde heruntergefahren oder in den Restmodus versetzt";
                    break;
                case CHIAKI_QUIT_REASON_PSN_REGIST_FAILED:
                    reason = "PSN-Registrierung fehlgeschlagen";
                    break;
                default:
                    reason = event->quit.reason_str ? event->quit.reason_str
                                                    : chiaki_quit_reason_string(event->quit.reason);
                    break;
            }
            rp_copy(quit_reason_text, sizeof(quit_reason_text), reason ? reason : "Session beendet");
            set_status(quit_reason_text);
            break;
        }
        case CHIAKI_EVENT_RUMBLE:
            on_rumble(event->rumble.left, event->rumble.right);
            break;
        case CHIAKI_EVENT_LED_COLOR:
            on_light(event->led_state);
            break;
        case CHIAKI_EVENT_PLAYER_INDEX:
            on_player_index(event->player_index);
            break;
        case CHIAKI_EVENT_MOTION_RESET:
            if (rumble_pad >= 0)
                scePadResetOrientation(rumble_pad);
            break;
        case CHIAKI_EVENT_NICKNAME_RECEIVED:
        {
            char nickname[33];
            memcpy(nickname, event->server_nickname, 32);
            nickname[32] = 0;
            rp_copy(host_label, sizeof(host_label), nickname);
            break;
        }
        case CHIAKI_EVENT_VIDEO_FEC_FAILURE:
            if (!event->video_fec_failure.idr_request_sent)
                request_idr();
            break;
        default:
            break;
    }
}

void RpBackend::on_rumble(uint8_t left, uint8_t right)
{
    if (rumble_pad < 0)
        return;
    if (left == last_left && right == last_right)
        return;
    last_left = left;
    last_right = right;
    OrbisPadVibeParam param;
    param.lgMotor = left;
    param.smMotor = right;
    scePadSetVibration(rumble_pad, &param);
}

void RpBackend::on_light(const uint8_t *rgb)
{
    if (rumble_pad < 0 || !rgb)
        return;
    OrbisPadColor color;
    color.r = rgb[0];
    color.g = rgb[1];
    color.b = rgb[2];
    color.a = 255;
    scePadSetLightBar(rumble_pad, &color);
    led_from_game = true;
}

void RpBackend::on_player_index(uint8_t index)
{
    if (rumble_pad < 0 || led_from_game)
        return;
    OrbisPadColor color;
    color.a = 255;
    switch (index)
    {
        case 0:
        case 1: color.r = 0; color.g = 0; color.b = 255; break;
        case 2: color.r = 255; color.g = 0; color.b = 0; break;
        case 3: color.r = 0; color.g = 255; color.b = 0; break;
        default: color.r = 255; color.g = 0; color.b = 255; break;
    }
    scePadSetLightBar(rumble_pad, &color);
}

void RpBackend::set_controller(const OrbisPadData &pad)
{
    if (!session_started)
        return;

    ChiakiControllerState state;
    chiaki_controller_state_set_idle(&state);
    state.l2_state = pad.analogButtons.l2;
    state.r2_state = pad.analogButtons.r2;
    state.left_x = (int16_t)(((int)pad.leftStick.x - 128) * 258);
    state.left_y = (int16_t)(((int)pad.leftStick.y - 128) * 258);
    state.right_x = (int16_t)(((int)pad.rightStick.x - 128) * 258);
    state.right_y = (int16_t)(((int)pad.rightStick.y - 128) * 258);

    if (pad.buttons & ORBIS_PAD_BUTTON_CROSS)    state.buttons |= CHIAKI_CONTROLLER_BUTTON_CROSS;
    if (pad.buttons & ORBIS_PAD_BUTTON_CIRCLE)   state.buttons |= CHIAKI_CONTROLLER_BUTTON_MOON;
    if (pad.buttons & ORBIS_PAD_BUTTON_SQUARE)   state.buttons |= CHIAKI_CONTROLLER_BUTTON_BOX;
    if (pad.buttons & ORBIS_PAD_BUTTON_TRIANGLE) state.buttons |= CHIAKI_CONTROLLER_BUTTON_PYRAMID;
    if (pad.buttons & ORBIS_PAD_BUTTON_LEFT)     state.buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT;
    if (pad.buttons & ORBIS_PAD_BUTTON_RIGHT)    state.buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT;
    if (pad.buttons & ORBIS_PAD_BUTTON_UP)       state.buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_UP;
    if (pad.buttons & ORBIS_PAD_BUTTON_DOWN)     state.buttons |= CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN;
    if (pad.buttons & ORBIS_PAD_BUTTON_L1)       state.buttons |= CHIAKI_CONTROLLER_BUTTON_L1;
    if (pad.buttons & ORBIS_PAD_BUTTON_R1)       state.buttons |= CHIAKI_CONTROLLER_BUTTON_R1;
    if (pad.buttons & ORBIS_PAD_BUTTON_L3)       state.buttons |= CHIAKI_CONTROLLER_BUTTON_L3;
    if (pad.buttons & ORBIS_PAD_BUTTON_R3)       state.buttons |= CHIAKI_CONTROLLER_BUTTON_R3;
    if (pad.buttons & ORBIS_PAD_BUTTON_OPTIONS)  state.buttons |= CHIAKI_CONTROLLER_BUTTON_OPTIONS;
    if (pad.buttons & ORBIS_PAD_BUTTON_TOUCH_PAD) state.buttons |= CHIAKI_CONTROLLER_BUTTON_TOUCHPAD;
    if (pad.buttons & ORBIS_PAD_BUTTON_L2)       state.l2_state = 255;
    if (pad.buttons & ORBIS_PAD_BUTTON_R2)       state.r2_state = 255;

    /* Der DS4 liefert zwei Finger mit stabilen IDs. Sie werden direkt
     * uebernommen, damit ein abgehobener Finger den anderen nicht verschiebt. */
    state.touches[0].id = -1;
    state.touches[1].id = -1;
    int fingers = pad.touch.fingers;
    if (fingers > 2)
        fingers = 2;
    for (int index = 0; index < fingers; index++)
    {
        int touch_x = pad.touch.touch[index].x;
        int touch_y = pad.touch.touch[index].y;
        if (touch_x < 0) touch_x = 0;
        if (touch_x > 1919) touch_x = 1919;
        if (touch_y < 0) touch_y = 0;
        if (touch_y > 942) touch_y = 942;
        state.touches[index].id = (int8_t)(pad.touch.touch[index].finger & 0x7F);
        state.touches[index].x = (uint16_t)touch_x;
        state.touches[index].y = (uint16_t)((touch_y * 1079 + 471) / 942);
    }

    /* DS4-Bewegung: Drehrate in rad/s, Beschleunigung in g und die vom
     * Controller selbst berechnete Orientierung. */
    state.gyro_x = pad.vel.x;
    state.gyro_y = pad.vel.y;
    state.gyro_z = pad.vel.z;
    state.accel_x = pad.acell.x;
    state.accel_y = pad.acell.y;
    state.accel_z = pad.acell.z;
    state.orient_x = pad.quat.x;
    state.orient_y = pad.quat.y;
    state.orient_z = pad.quat.z;
    state.orient_w = pad.quat.w;

    chiaki_session_set_controller_state(&session, &state);
}

void RpBackend::release_controller()
{
    if (!session_started)
        return;
    ChiakiControllerState state;
    chiaki_controller_state_set_idle(&state);
    chiaki_session_set_controller_state(&session, &state);
}

void RpBackend::set_login_pin(const char *digits)
{
    if (!session_started || !digits)
        return;
    chiaki_session_set_login_pin(&session, (const uint8_t *)digits, strlen(digits));
    clear_login_pin_request();
}

void RpBackend::request_idr()
{
    if (session_started)
        chiaki_session_request_idr(&session);
}

/* ------------------------------------------------------------------------- */
/* Pairing                                                                   */
/* ------------------------------------------------------------------------- */

RpPairing::RpPairing()
{
    memset(&log, 0, sizeof(log));
    memset(&regist, 0, sizeof(regist));
    started = false;
    state_value = IDLE;
    memset(&host, 0, sizeof(host));
    message[0] = 0;
    chiaki_log_init(&log, CHIAKI_LOG_ERROR | CHIAKI_LOG_WARNING | CHIAKI_LOG_INFO,
                    log_callback, this);
}

RpPairing::~RpPairing()
{
    cancel();
    if (started)
    {
        chiaki_regist_fini(&regist);
        started = false;
    }
}

void RpPairing::log_callback(ChiakiLogLevel level, const char *msg, void *user)
{
    (void)level;
    (void)user;
    rp_log_write("pair", "%s", msg ? msg : "");
}

void RpPairing::get_message(char *out, size_t size)
{
    std::lock_guard<std::mutex> guard(message_mutex);
    rp_copy(out, size, message);
}

bool RpPairing::begin(const char *address, const char *pin, const char *account_b64,
                      char *error, size_t error_size)
{
    if (started)
    {
        cancel();
        chiaki_regist_fini(&regist);
        started = false;
    }
    state_value = IDLE;
    memset(&host, 0, sizeof(host));

    if (!address || !address[0])
    {
        snprintf(error, error_size, "Adresse fehlt");
        return false;
    }

    uint32_t pin_value = 0;
    for (const char *cursor = pin; cursor && *cursor; cursor++)
    {
        if (*cursor < '0' || *cursor > '9')
        {
            snprintf(error, error_size, "PIN darf nur Ziffern enthalten");
            return false;
        }
        pin_value = pin_value * 10 + (uint32_t)(*cursor - '0');
    }
    if (pin_value == 0 || rp_strlen(pin) > 8)
    {
        snprintf(error, error_size, "PIN muss 1 bis 8 Ziffern haben");
        return false;
    }

    uint8_t account[CHIAKI_PSN_ACCOUNT_ID_SIZE];
    memset(account, 0, sizeof(account));
    bool has_account = rp_decode_account_id(account_b64, account, sizeof(account));

    ChiakiRegistInfo info;
    memset(&info, 0, sizeof(info));
    info.target = CHIAKI_TARGET_PS5_1;
    info.host = address;
    info.broadcast = false;
    info.psn_online_id = 0;
    memcpy(info.psn_account_id, account, sizeof(info.psn_account_id));
    info.pin = pin_value;
    info.console_pin = pin_value;
    info.holepunch_info = 0;

    if (!has_account)
    {
        snprintf(error, error_size,
                 "PSN-Account-ID fehlt. In den Einstellungen als Base64 eintragen.");
        return false;
    }

    state_value = RUNNING;
    {
        std::lock_guard<std::mutex> guard(message_mutex);
        rp_copy(message, sizeof(message), "Pairing laeuft - PIN auf der PS5 bestaetigen");
    }

    ChiakiErrorCode rc = chiaki_regist_start(&regist, &log, &info, regist_callback, this);
    if (rc != CHIAKI_ERR_SUCCESS)
    {
        state_value = FAILED;
        snprintf(error, error_size, "Registrierung: %s", chiaki_error_string(rc));
        return false;
    }
    started = true;
    return true;
}

void RpPairing::regist_callback(ChiakiRegistEvent *event, void *user)
{
    RpPairing *pairing = (RpPairing *)user;
    if (!event)
        return;

    std::lock_guard<std::mutex> guard(pairing->message_mutex);
    if (event->type == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS && event->registered_host)
    {
        ChiakiRegisteredHost *registered = event->registered_host;
        memset(&pairing->host, 0, sizeof(pairing->host));
        char nickname[33];
        memcpy(nickname, registered->server_nickname, 32);
        nickname[32] = 0;
        rp_copy(pairing->host.name, sizeof(pairing->host.name),
                nickname[0] ? nickname : "PS5");
        memcpy(pairing->host.regist_key, registered->rp_regist_key,
               sizeof(pairing->host.regist_key));
        memcpy(pairing->host.morning, registered->rp_key, sizeof(pairing->host.morning));
        memcpy(pairing->host.server_mac, registered->server_mac,
               sizeof(pairing->host.server_mac));
        pairing->host.valid = true;
        pairing->state_value = SUCCESS;
        rp_copy(pairing->message, sizeof(pairing->message), "Pairing erfolgreich");
    }
    else if (event->type == CHIAKI_REGIST_EVENT_TYPE_FINISHED_CANCELED)
    {
        pairing->state_value = FAILED;
        rp_copy(pairing->message, sizeof(pairing->message), "Pairing abgebrochen");
    }
    else
    {
        pairing->state_value = FAILED;
        rp_copy(pairing->message, sizeof(pairing->message),
                "Pairing fehlgeschlagen - PIN und Account-ID pruefen");
    }
}

void RpPairing::poll()
{
    if (started && state_value != RUNNING)
    {
        chiaki_regist_fini(&regist);
        started = false;
    }
}

void RpPairing::cancel()
{
    if (started && state_value == RUNNING)
        chiaki_regist_stop(&regist);
}
