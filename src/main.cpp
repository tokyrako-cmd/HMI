#include <lvgl.h>
#include "lgfx.h"
#include "protocol.h"

HardwareSerial HpuSerial(1);

// =====================================================
// ENUM MODES HPU
// =====================================================

enum WorkMode {
    MODE_IDLE,
    MODE_CONSTANT_FLUSH,
    MODE_PULSE_FLUSH,
    MODE_PIPE_TEST,
    MODE_MOTION,
    MODE_FAULT
};

// =====================================================
// ENUM PAGES IHM
// =====================================================

enum UiPage {
    PAGE_HOME,
    PAGE_PARAM,
    PAGE_CONSTANT_FLUSH,
    PAGE_PULSE_FLUSH,
    PAGE_PIPE_TEST,
    PAGE_MOTION,
    PAGE_SETTINGS,
    PAGE_FAULT
};

// =====================================================
// STRUCTURE PARAMETRES
// =====================================================

struct HpuParams {
    int diameter_mm = 12;
    int loop_length_m = 20;
    int flush_cycles = 3;

    int discharge_pressure_bar = 80;
    int recharge_pressure_bar = 130;

    int test_pressure_bar = 120;
    int test_duration_s = 60;

    int pressure_max_a_bar = 130;
    int pressure_max_b_bar = 130;

    int log_frequency_ms = 500;
};

static HpuParams params;

// =====================================================
// VARIABLES GLOBALES IHM
// =====================================================

static WorkMode currentMode = MODE_IDLE;
static WorkMode requestedMode = MODE_IDLE;
static WorkMode pendingMode = MODE_IDLE;

static UiPage currentPage = PAGE_HOME;

static bool waitingHpuAck = false;
static uint32_t hpuAckStartMs = 0;
static const uint32_t HPU_ACK_TIMEOUT_MS = 5000;

static uint32_t homeOpenMs = 0;
static const uint32_t HOME_TIMEOUT_MS = 60000;

static bool alarmActive = false;
static String alarmText = "";

static uint8_t activeFaultMask = 0;
static uint8_t pendingFaultMask = 0;
// =====================================================
// OBJETS LVGL GLOBAUX
// =====================================================

static lv_obj_t* btnConstantFlush = NULL;
static lv_obj_t* btnPulseFlush = NULL;
static lv_obj_t* btnPipeTest = NULL;
static lv_obj_t* btnMotion = NULL;
static lv_obj_t* btnFaults = NULL;

static lv_obj_t* labelStatus = NULL;
static lv_obj_t* labelInfo = NULL;
static lv_obj_t* labelAlarm = NULL;

static lv_obj_t* modalConfirm = NULL;
static lv_obj_t* barPulsePressure = NULL;

// =====================================================
// DECLARATIONS DES FONCTIONS
// =====================================================

static void showHome();
static void showParamPage(WorkMode mode);
static void showSettings();
static void showActiveModePage();
static void showConstantFlushPage();
static void showPulseFlushPage();
static void showPipeTestPage();
static void showMotionPage();
static void showFaultPage();
static void updateAlarmDisplay();
static void updateFaultButton();

// =====================================================
// CONVERSIONS MODES
// =====================================================

static const char* modeToText(WorkMode mode)
{
    switch (mode) {
        case MODE_IDLE:           return "EN ATTENTE";
        case MODE_CONSTANT_FLUSH: return "RINCAGE CONTINU";
        case MODE_PULSE_FLUSH:    return "RINCAGE PULSE";
        case MODE_PIPE_TEST:      return "EPREUVE";
        case MODE_MOTION:         return "MANOEUVRE";
        case MODE_FAULT:          return "DEFAUT";
        default:                  return "INCONNU";
    }
}

static const char* modeToProtocol(WorkMode mode)
{
    switch (mode) {
        case MODE_CONSTANT_FLUSH: return "CONTINUOUS_FLUSH";
        case MODE_PULSE_FLUSH:    return "PULSE_FLUSH";
        case MODE_PIPE_TEST:      return "PRESSURE_TEST";
        case MODE_MOTION:         return "MOTION";
        default:                  return "NONE";
    }
}

static WorkMode protocolToMode(const String& value)
{
    if (value == "CONTINUOUS_FLUSH") return MODE_CONSTANT_FLUSH;
    if (value == "PULSE_FLUSH")      return MODE_PULSE_FLUSH;
    if (value == "PRESSURE_TEST")    return MODE_PIPE_TEST;
    if (value == "MOTION")           return MODE_MOTION;
    return MODE_IDLE;
}

/*=====================================================
    CONVERSIONS DU FAULT BITFIELD en texte pour affichage
    (code de défaut sur 8 bits dans hpu module process)
// =====================================================*/
static const char* faultBitToText(uint8_t bit)
{
    switch (bit) {
        case 0: return "ARRET D'URGENCE";
        case 1: return "NIVEAU HUILE BAS";
        case 2: return "PRESSION MAX A";
        case 3: return "PRESSION MAX B";
        case 4: return "PERTE LIAISON REMOTE";
        case 5: return "TIMEOUT MANOEUVRE";
        default: return "DEFAUT INCONNU";
    }
}
// =====================================================
// OUTILS PAGE
// =====================================================

static void clearPage()
{
    lv_obj_clean(lv_scr_act());
    lv_obj_set_style_bg_color(lv_scr_act(), lv_color_hex(0x202020), 0);

    labelStatus = NULL;
    labelInfo = NULL;
    labelAlarm = NULL;

    btnConstantFlush = NULL;
    btnPulseFlush = NULL;
    btnPipeTest = NULL;
    btnMotion = NULL;
    btnFaults = NULL;

    barPulsePressure = NULL;
}

static lv_obj_t* createLabel(const char* txt, lv_align_t align, int x, int y)
{
    lv_obj_t* label = lv_label_create(lv_scr_act());
    lv_label_set_text(label, txt);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_align(label, align, x, y);
    return label;
}

static lv_obj_t* createButton(const char* txt, int x, int y, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t* btn = lv_btn_create(lv_scr_act());
    lv_obj_set_size(btn, w, h);
    lv_obj_set_pos(btn, x, y);

    if (cb != NULL) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);
    }

    lv_obj_t* label = lv_label_create(btn);
    lv_label_set_text(label, txt);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_16, 0);
    lv_obj_center(label);

    return btn;
}

// =====================================================
// BOUTONS / STATUTS
// =====================================================

static void setButtonColor(lv_obj_t* btn, bool active)
{
    if (btn == NULL) return;

    if (active) {
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x1FAE4B), 0);
    } else {
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x555555), 0);
    }
}

static void updateModeButtons()
{
    setButtonColor(btnConstantFlush, currentMode == MODE_CONSTANT_FLUSH);
    setButtonColor(btnPulseFlush,    currentMode == MODE_PULSE_FLUSH);
    setButtonColor(btnPipeTest,      currentMode == MODE_PIPE_TEST);
    setButtonColor(btnMotion,        currentMode == MODE_MOTION);
}

static void updateFaultButton()
{
    if (btnFaults == NULL) return;

    if (activeFaultMask != 0) {
        lv_obj_set_style_bg_color(btnFaults, lv_color_hex(0xC00000), 0);
    }
    else if (pendingFaultMask != 0) {
        lv_obj_set_style_bg_color(btnFaults, lv_color_hex(0xD8A000), 0);
    }
    else {
        lv_obj_set_style_bg_color(btnFaults, lv_color_hex(0x555555), 0);
    }
}

static void updateStatus()
{
    if (labelStatus == NULL) return;

    char txt[96];
    snprintf(txt, sizeof(txt), "MODE ACTIF : %s", modeToText(currentMode));
    lv_label_set_text(labelStatus, txt);
}

// =====================================================
// ENVOI PARAMETRES VERS ESP_HPU
// =====================================================

static void sendAllParamsToHpu(WorkMode mode)
{
    protocolSendSet("DIAMETER_MM", String(params.diameter_mm));
    protocolSendSet("LOOP_LENGTH_M", String(params.loop_length_m));
    protocolSendSet("FLUSH_CYCLES", String(params.flush_cycles));

    if (mode == MODE_PULSE_FLUSH) {
        protocolSendSet("DISCHARGE_PRESSURE_BAR", String(params.discharge_pressure_bar));
        protocolSendSet("RECHARGE_PRESSURE_BAR", String(params.recharge_pressure_bar));
    }

    if (mode == MODE_PIPE_TEST) {
        protocolSendSet("PRESSURE_TEST_BAR", String(params.test_pressure_bar));
        protocolSendSet("PRESSURE_TEST_DURATION_S", String(params.test_duration_s));
    }

    if (mode == MODE_MOTION) {
        protocolSendSet("PRESSURE_MAX_A_BAR", String(params.pressure_max_a_bar));
        protocolSendSet("PRESSURE_MAX_B_BAR", String(params.pressure_max_b_bar));
    }

    protocolSendSet("LOG_FREQUENCY_MS", String(params.log_frequency_ms));
}

static void sendModeRequestToHpu(WorkMode mode)
{
    protocolSendCmd("WORKMODE", modeToProtocol(mode));
}

// =====================================================
// CALLBACKS COMMANDES HPU
// =====================================================

static void cbStopCycle(lv_event_t* e)
{
    protocolSendCmd("STOP");
}

static void cbPilotageA(lv_event_t* e)
{
    protocolSendCmd("LINE_A", "1");
}

static void cbPilotageB(lv_event_t* e)
{
    protocolSendCmd("LINE_B", "1");
}

static void cbAutoMaintien(lv_event_t* e)
{
    lv_obj_t* sw = lv_event_get_target(e);

    if (lv_obj_has_state(sw, LV_STATE_CHECKED)) {
        protocolSendSet("AUTO_MAINTIEN", "1");
    } else {
        protocolSendSet("AUTO_MAINTIEN", "0");
    }
}

// =====================================================
// RETOUR VALIDATION HPU
// =====================================================

static void handleHpuModeResponse(bool accepted)
{
    waitingHpuAck = false;

    if (accepted) {
        currentMode = pendingMode;
        pendingMode = MODE_IDLE;
        showActiveModePage();
    } else {
        if (labelInfo) {
            lv_label_set_text(labelInfo, "Demande refusee par ESP_HPU");
        }
    }

    updateModeButtons();
    updateStatus();
}

// =====================================================
// RECEPTION PROTOCOLE HPU
// =====================================================

static void onHpuMessage(ProtocolMessageType type, const String& key, const String& value)
{
    if (type == MSG_ACK) {
        if (key == "WORKMODE") {
            handleHpuModeResponse(true);
            return;
        }

        if (key == "RESET_FAULT") {
            activeFaultMask = 0;
            pendingFaultMask = 0;

            updateFaultButton();

            if (currentPage == PAGE_FAULT) {
                showFaultPage();
            }

            return;
        }
    }

    if (type == MSG_NACK) {
        if (key == "WORKMODE") {
            handleHpuModeResponse(false);
            return;
        }

        if (labelInfo) {
            String txt = "Refus ESP_HPU : " + key + " / " + value;
            lv_label_set_text(labelInfo, txt.c_str());
        }

        return;
    }

    if (type == MSG_DATA) {
        if (key == "WORKMODE") {
            currentMode = protocolToMode(value);
            updateStatus();
            updateModeButtons();
            return;
        }

        if (key == "ALARM") {
            alarmActive = (value != "NONE");
            alarmText = value;
            updateAlarmDisplay();
            return;
        }

        if (key == "FAULT_ACTIVE_MASK") {
            activeFaultMask = (uint8_t)value.toInt();

            updateFaultButton();

            if (currentPage == PAGE_FAULT) {
                showFaultPage();
            }

            return;
        }

        if (key == "FAULT_PENDING_MASK") {
            pendingFaultMask = (uint8_t)value.toInt();

            updateFaultButton();

            if (currentPage == PAGE_FAULT) {
                showFaultPage();
            }

            return;
        }
    }

    if (type == MSG_ALARM) {
        String alarm = value.length() > 0 ? value : key;

        alarmActive = (alarm != "NONE");
        alarmText = alarm;

        updateAlarmDisplay();
        return;
    }
}

// =====================================================
// CALLBACK RAFRAICHIR PAGE PARAMETRAGE
// =====================================================

static void refreshParamPage()
{
    showParamPage(requestedMode);
}

// =====================================================
// CALLBACKS PARAMETRES COMMUNS
// =====================================================

static void diameterMinus(lv_event_t* e) { params.diameter_mm--; if (params.diameter_mm < 1) params.diameter_mm = 1; refreshParamPage(); }
static void diameterPlus(lv_event_t* e)  { params.diameter_mm++; refreshParamPage(); }

static void lengthMinus(lv_event_t* e) { params.loop_length_m--; if (params.loop_length_m < 1) params.loop_length_m = 1; refreshParamPage(); }
static void lengthPlus(lv_event_t* e)  { params.loop_length_m++; refreshParamPage(); }

static void cyclesMinus(lv_event_t* e) { params.flush_cycles--; if (params.flush_cycles < 1) params.flush_cycles = 1; refreshParamPage(); }
static void cyclesPlus(lv_event_t* e)  { params.flush_cycles++; refreshParamPage(); }

// =====================================================
// CALLBACKS PARAMETRES RINCAGE PULSE
// =====================================================

static void dischargeMinus(lv_event_t* e)
{
    params.discharge_pressure_bar -= 5;
    if (params.discharge_pressure_bar < 50) params.discharge_pressure_bar = 50;
    refreshParamPage();
}

static void dischargePlus(lv_event_t* e)
{
    params.discharge_pressure_bar += 5;
    if (params.discharge_pressure_bar > 130) params.discharge_pressure_bar = 130;
    refreshParamPage();
}

static void rechargeMinus(lv_event_t* e)
{
    params.recharge_pressure_bar -= 5;
    if (params.recharge_pressure_bar < 80) params.recharge_pressure_bar = 80;
    refreshParamPage();
}

static void rechargePlus(lv_event_t* e)
{
    params.recharge_pressure_bar += 5;
    if (params.recharge_pressure_bar > 155) params.recharge_pressure_bar = 155;
    refreshParamPage();
}

// =====================================================
// CALLBACKS PARAMETRES EPREUVE
// =====================================================

static void testPressureMinus(lv_event_t* e) { params.test_pressure_bar -= 5; if (params.test_pressure_bar < 1) params.test_pressure_bar = 1; refreshParamPage(); }
static void testPressurePlus(lv_event_t* e)  { params.test_pressure_bar += 5; refreshParamPage(); }

static void testDurationMinus(lv_event_t* e) { params.test_duration_s -= 10; if (params.test_duration_s < 10) params.test_duration_s = 10; refreshParamPage(); }
static void testDurationPlus(lv_event_t* e)  { params.test_duration_s += 10; refreshParamPage(); }

// =====================================================
// CALLBACKS PARAMETRES MANOEUVRE
// =====================================================

static void pressureAMinus(lv_event_t* e) { params.pressure_max_a_bar -= 5; if (params.pressure_max_a_bar < 1) params.pressure_max_a_bar = 1; refreshParamPage(); }
static void pressureAPlus(lv_event_t* e)  { params.pressure_max_a_bar += 5; refreshParamPage(); }

static void pressureBMinus(lv_event_t* e) { params.pressure_max_b_bar -= 5; if (params.pressure_max_b_bar < 1) params.pressure_max_b_bar = 1; refreshParamPage(); }
static void pressureBPlus(lv_event_t* e)  { params.pressure_max_b_bar += 5; refreshParamPage(); }

// =====================================================
// CALLBACKS PARAMETRES REGLAGES
// =====================================================

static void logFreqMinus(lv_event_t* e)
{
    params.log_frequency_ms -= 100;
    if (params.log_frequency_ms < 100) params.log_frequency_ms = 100;
    showSettings();
}

static void logFreqPlus(lv_event_t* e)
{
    params.log_frequency_ms += 100;
    showSettings();
}

// =====================================================
// CREATION LIGNE PARAMETRE
// =====================================================

static void createParamLine(const char* name, int value, const char* unit, int y, lv_event_cb_t minusCb, lv_event_cb_t plusCb)
{
    char txt[96];
    snprintf(txt, sizeof(txt), "%s : %d %s", name, value, unit);

    createLabel(txt, LV_ALIGN_TOP_MID, 0, y);

    createButton("-", 145, y + 32, 90, 45, minusCb);
    createButton("+", 565, y + 32, 90, 45, plusCb);
}

// =====================================================
// CALLBACK ANNULER / VALIDER PARAMETRAGE
// =====================================================

static void cbCancel(lv_event_t* e)
{
    requestedMode = MODE_IDLE;
    showHome();
}

static void cbValidate(lv_event_t* e)
{
    pendingMode = requestedMode;
    waitingHpuAck = true;
    hpuAckStartMs = millis();

    sendAllParamsToHpu(pendingMode);
    sendModeRequestToHpu(pendingMode);

    if (labelInfo) {
        lv_label_set_text(labelInfo, "Demande envoyee a ESP_HPU...");
    }
}

// =====================================================
// FENETRE CONFIRMATION
// =====================================================

static void closeConfirmModal()
{
    if (modalConfirm != NULL) {
        lv_obj_del(modalConfirm);
        modalConfirm = NULL;
    }
}

static void cbConfirmNo(lv_event_t* e)
{
    closeConfirmModal();
}

static void cbConfirmYes(lv_event_t* e)
{
    closeConfirmModal();
    showParamPage(requestedMode);
}

static void showConfirmChangeMode(WorkMode newMode)
{
    requestedMode = newMode;

    modalConfirm = lv_obj_create(lv_scr_act());
    lv_obj_set_size(modalConfirm, 560, 230);
    lv_obj_center(modalConfirm);
    lv_obj_set_style_bg_color(modalConfirm, lv_color_hex(0x303030), 0);

    lv_obj_t* msg = lv_label_create(modalConfirm);
    lv_label_set_text(msg, "Un mode est deja actif.\nDemander le changement de mode ?");
    lv_obj_set_style_text_font(msg, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(msg, lv_color_white(), 0);
    lv_obj_align(msg, LV_ALIGN_TOP_MID, 0, 30);

    lv_obj_t* btnYes = lv_btn_create(modalConfirm);
    lv_obj_set_size(btnYes, 160, 60);
    lv_obj_align(btnYes, LV_ALIGN_BOTTOM_LEFT, 70, -30);
    lv_obj_add_event_cb(btnYes, cbConfirmYes, LV_EVENT_CLICKED, NULL);

    lv_obj_t* labelYes = lv_label_create(btnYes);
    lv_label_set_text(labelYes, "OUI");
    lv_obj_center(labelYes);

    lv_obj_t* btnNo = lv_btn_create(modalConfirm);
    lv_obj_set_size(btnNo, 160, 60);
    lv_obj_align(btnNo, LV_ALIGN_BOTTOM_RIGHT, -70, -30);
    lv_obj_add_event_cb(btnNo, cbConfirmNo, LV_EVENT_CLICKED, NULL);

    lv_obj_t* labelNo = lv_label_create(btnNo);
    lv_label_set_text(labelNo, "NON");
    lv_obj_center(labelNo);
}

// =====================================================
// DEMANDE CHANGEMENT MODE
// =====================================================

static void requestMode(WorkMode mode)
{
    requestedMode = mode;

    if (currentMode != MODE_IDLE && currentMode != mode) {
        showConfirmChangeMode(mode);
        return;
    }

    showParamPage(mode);
}

// =====================================================
// CALLBACKS HOME
// =====================================================

static void cbConstantFlush(lv_event_t* e) { requestMode(MODE_CONSTANT_FLUSH); }
static void cbPulseFlush(lv_event_t* e)    { requestMode(MODE_PULSE_FLUSH); }
static void cbPipeTest(lv_event_t* e)      { requestMode(MODE_PIPE_TEST); }
static void cbMotion(lv_event_t* e)        { requestMode(MODE_MOTION); }
static void cbSettings(lv_event_t* e)      { showSettings(); }

// =====================================================
// PAGE HOME
// =====================================================

static void showHome()
{
    clearPage();

    currentPage = PAGE_HOME;
    homeOpenMs = millis();

    createLabel("IHM_HPU - HOME", LV_ALIGN_TOP_MID, 0, 20);

    btnConstantFlush = createButton("RINCAGE\nCONTINU", 70, 115, 220, 90, cbConstantFlush);
    btnPulseFlush    = createButton("RINCAGE\nPULSE", 510, 115, 220, 90, cbPulseFlush);

    btnPipeTest = createButton("EPREUVE", 70, 250, 220, 90, cbPipeTest);
    btnMotion   = createButton("MANOEUVRE", 510, 250, 220, 90, cbMotion);

    btnFaults = createButton("DEFAUTS", 70, 365, 180, 65, [](lv_event_t* e) {
        showFaultPage();
    });

    createButton("REGLAGES", 310, 365, 180, 65, cbSettings);

    labelStatus = createLabel("MODE ACTIF : EN ATTENTE", LV_ALIGN_BOTTOM_MID, 0, -35);
    labelInfo = createLabel("Selectionner un mode", LV_ALIGN_BOTTOM_MID, 0, -10);

    updateFaultButton();
    updateModeButtons();
    updateStatus();
}

// =====================================================
// PAGE PARAMETRAGE MODE
// =====================================================

static void showParamPage(WorkMode mode)
{
    clearPage();

    currentPage = PAGE_PARAM;
    requestedMode = mode;

    char title[96];
    snprintf(title, sizeof(title), "PARAMETRAGE : %s", modeToText(mode));
    createLabel(title, LV_ALIGN_TOP_MID, 0, 15);

    int y = 65;

    if (mode == MODE_CONSTANT_FLUSH || mode == MODE_PULSE_FLUSH || mode == MODE_PIPE_TEST) {
        createParamLine("Diametre interieur", params.diameter_mm, "mm", y, diameterMinus, diameterPlus);
        y += 95;

        createParamLine("Longueur boucle", params.loop_length_m, "m", y, lengthMinus, lengthPlus);
        y += 95;

        createParamLine("Cycles rincage", params.flush_cycles, "", y, cyclesMinus, cyclesPlus);
        y += 95;
    }

    if (mode == MODE_PULSE_FLUSH) {
        createParamLine("Pression decharge", params.discharge_pressure_bar, "bar", y, dischargeMinus, dischargePlus);
        y += 95;

        createParamLine("Pression recharge", params.recharge_pressure_bar, "bar", y, rechargeMinus, rechargePlus);
        y += 95;
    }

    if (mode == MODE_PIPE_TEST) {
        createParamLine("Pression epreuve", params.test_pressure_bar, "bar", y, testPressureMinus, testPressurePlus);
        y += 95;

        createParamLine("Duree test", params.test_duration_s, "s", y, testDurationMinus, testDurationPlus);
        y += 95;
    }

    if (mode == MODE_MOTION) {
        createParamLine("Pression max A", params.pressure_max_a_bar, "bar", y, pressureAMinus, pressureAPlus);
        y += 95;

        createParamLine("Pression max B", params.pressure_max_b_bar, "bar", y, pressureBMinus, pressureBPlus);
        y += 95;
    }

    createButton("VALIDER", 170, 395, 190, 60, cbValidate);
    createButton("ANNULER", 440, 395, 190, 60, cbCancel);

    labelInfo = createLabel("Modifier puis valider", LV_ALIGN_BOTTOM_MID, 0, -5);
}

// =====================================================
// PAGE REGLAGES
// =====================================================

static void showSettings()
{
    clearPage();

    currentPage = PAGE_SETTINGS;

    createLabel("REGLAGES HMI_HPU", LV_ALIGN_TOP_MID, 0, 20);

    createLabel("Dossier enregistrement flush :", LV_ALIGN_TOP_MID, 0, 90);
    createLabel("FLUSH_LOG", LV_ALIGN_TOP_MID, 0, 125);

    createParamLine("Frequence enregistrement", params.log_frequency_ms, "ms", 185, logFreqMinus, logFreqPlus);

    createButton("HOME", 300, 380, 200, 60, [](lv_event_t* e) {
        showHome();
    });

    labelInfo = createLabel("SD sur HMI_HPU - HPU envoie les donnees", LV_ALIGN_BOTTOM_MID, 0, -15);
}

// =====================================================
// PAGE ACTIVE SELON MODE
// =====================================================

static void showActiveModePage()
{
    switch (currentMode) {
        case MODE_CONSTANT_FLUSH: showConstantFlushPage(); break;
        case MODE_PULSE_FLUSH:    showPulseFlushPage();    break;
        case MODE_PIPE_TEST:      showPipeTestPage();      break;
        case MODE_MOTION:         showMotionPage();        break;
        case MODE_FAULT:          showFaultPage();         break;
        default:                  showHome();              break;
    }
}

// =====================================================
// PAGES MODES
// =====================================================

static void showConstantFlushPage()
{
    clearPage();
    currentPage = PAGE_CONSTANT_FLUSH;

    createButton("HOME", 20, 20, 110, 55, [](lv_event_t* e) { showHome(); });
    createButton("ARRET", 650, 20, 120, 55, cbStopCycle);

    createLabel("RINCAGE CONTINU", LV_ALIGN_TOP_MID, 0, 25);
    createLabel("Temps restant : -- s", LV_ALIGN_CENTER, 0, -60);
    createLabel("Pression A : -- bar", LV_ALIGN_CENTER, 0, -10);
    createLabel("Pression B : -- bar", LV_ALIGN_CENTER, 0, 40);

    labelAlarm = createLabel("", LV_ALIGN_BOTTOM_MID, 0, -20);
}

static void showPulseFlushPage()
{
    clearPage();
    currentPage = PAGE_PULSE_FLUSH;

    createButton("HOME", 20, 20, 110, 55, [](lv_event_t* e) { showHome(); });
    createButton("ARRET", 650, 20, 120, 55, cbStopCycle);

    createLabel("RINCAGE PULSE", LV_ALIGN_TOP_MID, 0, 25);
    createLabel("Temps restant : -- s", LV_ALIGN_CENTER, 0, -90);
    createLabel("Pression A : -- bar", LV_ALIGN_CENTER, 0, -50);
    createLabel("Pression B : -- bar", LV_ALIGN_CENTER, 0, -10);

    barPulsePressure = lv_bar_create(lv_scr_act());
    lv_obj_set_size(barPulsePressure, 500, 30);
    lv_obj_align(barPulsePressure, LV_ALIGN_CENTER, 0, 55);
    lv_bar_set_range(barPulsePressure, params.discharge_pressure_bar, params.recharge_pressure_bar);
    lv_bar_set_value(barPulsePressure, params.discharge_pressure_bar, LV_ANIM_OFF);

    labelAlarm = createLabel("", LV_ALIGN_BOTTOM_MID, 0, -20);
}

static void showPipeTestPage()
{
    clearPage();
    currentPage = PAGE_PIPE_TEST;

    createButton("HOME", 20, 20, 110, 55, [](lv_event_t* e) { showHome(); });
    createButton("ARRET", 650, 20, 120, 55, cbStopCycle);

    createLabel("EPREUVE", LV_ALIGN_TOP_MID, 0, 25);
    createLabel("Temps restant : -- s", LV_ALIGN_CENTER, 0, -60);
    createLabel("Pression A : -- bar", LV_ALIGN_CENTER, 0, -10);
    createLabel("Pression B : -- bar", LV_ALIGN_CENTER, 0, 40);

    labelAlarm = createLabel("", LV_ALIGN_BOTTOM_MID, 0, -20);
}

static void showMotionPage()
{
    clearPage();
    currentPage = PAGE_MOTION;

    createButton("HOME", 20, 20, 110, 55, [](lv_event_t* e) { showHome(); });
    createButton("ARRET", 650, 20, 120, 55, cbStopCycle);

    createLabel("MANOEUVRE", LV_ALIGN_TOP_MID, 0, 25);
    createLabel("Pression A : -- bar", LV_ALIGN_CENTER, 0, -120);
    createLabel("Pression B : -- bar", LV_ALIGN_CENTER, 0, -85);

    createLabel("EV A : --", LV_ALIGN_CENTER, -180, -40);
    createLabel("EV B : --", LV_ALIGN_CENTER, 180, -40);

    createButton("PILOTAGE A", 120, 245, 220, 65, cbPilotageA);
    createButton("PILOTAGE B", 460, 245, 220, 65, cbPilotageB);

    createLabel("Auto-maintien", LV_ALIGN_CENTER, -80, 70);

    lv_obj_t* swAuto = lv_switch_create(lv_scr_act());
    lv_obj_align(swAuto, LV_ALIGN_CENTER, 100, 70);
    lv_obj_add_event_cb(swAuto, cbAutoMaintien, LV_EVENT_VALUE_CHANGED, NULL);

    createLabel("Derniere manoeuvre : -- s", LV_ALIGN_CENTER, 0, 125);
    createLabel("Manoeuvre en cours : -- s", LV_ALIGN_CENTER, 0, 160);

    labelAlarm = createLabel("", LV_ALIGN_BOTTOM_MID, 0, -20);
}

// =====================================================
// PAGE DEFAUT
// =====================================================

static void showFaultPage()
{
    clearPage();
    currentPage = PAGE_FAULT;

    createLabel("DEFAUTS HPU", LV_ALIGN_TOP_MID, 0, 25);

    createButton("HOME", 20, 20, 110, 55, [](lv_event_t* e) {
        showHome();
    });

    createButton("ACQUITTER", 620, 20, 150, 55, [](lv_event_t* e) {
        protocolSendCmd("RESET_FAULT");
    });

    int y = 110;

    for (uint8_t bit = 0; bit < 8; bit++) {
        uint8_t mask = (1 << bit);

        bool isActive = activeFaultMask & mask;
        bool isPending = pendingFaultMask & mask;

        if (!isActive && !isPending) continue;

        lv_obj_t* lbl = createLabel(
            faultBitToText(bit),
            LV_ALIGN_TOP_LEFT,
            80,
            y
        );

        if (isActive) {
            lv_obj_set_style_text_color(lbl, lv_color_hex(0xFF4040), 0);
        } else {
            lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFD000), 0);
        }

        y += 45;
    }

    if (activeFaultMask == 0 && pendingFaultMask == 0) {
        lv_obj_t* lbl = createLabel("Aucun defaut", LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(0x40FF40), 0);
    }
}

// =====================================================
// AFFICHAGE ALARME
// =====================================================

static void updateAlarmDisplay()
{
    if (labelAlarm == NULL) return;

    if (alarmActive) {
        lv_label_set_text(labelAlarm, alarmText.c_str());
        lv_obj_set_style_text_color(labelAlarm, lv_color_hex(0xFFA500), 0);
    } else {
        lv_label_set_text(labelAlarm, "");
    }
}

// =====================================================
// SETUP
// =====================================================

void setup()
{
    Serial.begin(115200);

    HpuSerial.begin(
        115200,
        SERIAL_8N1,
        44, // RX HMI
        43  // TX HMI
    );

    protocolInit(HpuSerial);
    protocolSetCallback(onHpuMessage);

    lcd.setup();

    showHome();
}

// =====================================================
// LOOP
// =====================================================

void loop()
{
    protocolLoop();

    lv_timer_handler();

    if (waitingHpuAck && millis() - hpuAckStartMs > HPU_ACK_TIMEOUT_MS) {
        waitingHpuAck = false;

        if (labelInfo) {
            lv_label_set_text(labelInfo, "Timeout reponse ESP_HPU");
        }
    }

    if (currentPage == PAGE_HOME &&
        currentMode != MODE_IDLE &&
        currentMode != MODE_FAULT &&
        millis() - homeOpenMs > HOME_TIMEOUT_MS) {
        showActiveModePage();
    }

    updateAlarmDisplay();

    delay(10);
}