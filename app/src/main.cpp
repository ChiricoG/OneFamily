#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/SystemService.h>

#include "common/graphics.h"
#include "common/log.h"
#include "config_manager.h"
#include "installer.h"
#include "ui.h"
#include "hid_profile.h"
#include "pkg_updater.h"
#include "pad_input.h"
#include "health.h"

static void notify_daemon_reload() {
    int rfd1 = sceKernelOpen("/data/onefamily/onefamily.reload", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (rfd1 >= 0) {
        sceKernelWrite(rfd1, "1\n", 2);
        sceKernelClose(rfd1);
    }
    int rfd2 = sceKernelOpen("/user/data/onefamily/onefamily.reload", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (rfd2 >= 0) {
        sceKernelWrite(rfd2, "1\n", 2);
        sceKernelClose(rfd2);
    }
}

static void send_vibe_to_daemon(uint8_t lgMotor, uint8_t smMotor) {
    static uint8_t s_last_sent_lg = 0;
    static uint8_t s_last_sent_sm = 0;
    static bool s_has_sent = false;

    if (s_has_sent && lgMotor == s_last_sent_lg && smMotor == s_last_sent_sm) {
        return; // State unchanged, avoid spamming filesystem I/O on 60fps render loop
    }
    s_last_sent_lg = lgMotor;
    s_last_sent_sm = smMotor;
    s_has_sent = true;

    if (lgMotor == 0 && smMotor == 0) {
        sceKernelUnlink("/data/onefamily/onefamily.vibe");
        sceKernelUnlink("/user/data/onefamily/onefamily.vibe");
        sceKernelUnlink("/data/GoldHEN/onefamily.vibe");
        s_has_sent = false;
    } else {
        mkdir("/data", 0777);
        mkdir("/data/onefamily", 0777);
        mkdir("/user", 0777);
        mkdir("/user/data", 0777);
        mkdir("/user/data/onefamily", 0777);
        int fd = sceKernelOpen("/data/onefamily/onefamily.vibe", O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd < 0) {
            fd = sceKernelOpen("/user/data/onefamily/onefamily.vibe", O_WRONLY | O_CREAT | O_TRUNC, 0666);
        }
        if (fd >= 0) {
            uint8_t data[2] = { lgMotor, smMotor };
            sceKernelWrite(fd, data, sizeof(data));
            sceKernelClose(fd);
        }
    }
}

static void refresh_pad_handles(int padHandles[4], int initialUserId) {
    OrbisUserServiceLoginUserIdList userList;
    memset(&userList, 0, sizeof(userList));
    bool hasUserList = (sceUserServiceGetLoginUserIdList(&userList) == 0);

    for (int i = 0; i < 4; i++) {
        // If handle is already valid and active, verify if it is alive
        if (padHandles[i] >= 0) {
            OrbisPadData testData;
            memset(&testData, 0, sizeof(testData));
            if (scePadReadState(padHandles[i], &testData) == 0 && testData.connected) {
                continue;
            }
            scePadClose(padHandles[i]);
            padHandles[i] = -1;
        }

        // Open controller for user slot i if that user is logged in
        if (hasUserList && userList.userId[i] != ORBIS_USER_SERVICE_USER_ID_INVALID) {
            padHandles[i] = scePadOpen(userList.userId[i], 0, 0, NULL);
        } else if (!hasUserList && i == 0 && initialUserId >= 0) {
            // Fallback strictly for Player 1 only if user listing failed
            padHandles[0] = scePadOpen(initialUserId, 0, 0, NULL);
        }
    }
}

// Reads the four controllers once per frame
static void read_pads(const int padHandles[4], PadSample pads[4]) {
    for (int i = 0; i < 4; i++) {
        memset(&pads[i], 0, sizeof(pads[i]));
        if (padHandles[i] < 0) continue;
        OrbisPadData samples[16];
        memset(samples, 0, sizeof(samples));
        int n = scePadRead(padHandles[i], samples, 16);
        if (n > 0) {
            for (int s = 0; s < n; s++) {
                if (samples[s].connected) pads[i].buttons |= samples[s].buttons;
            }
            pads[i].data = samples[n - 1];
            pads[i].connected = samples[n - 1].connected;
        } else if (scePadReadState(padHandles[i], &pads[i].data) == 0 && pads[i].data.connected) {
            pads[i].buttons = pads[i].data.buttons;
            pads[i].connected = true;
        }
    }
}

static void stop_vibration(const int padHandles[4], TesterState& tester) {
    tester.rumbleFrames = 0;
    if (tester.rumblePhase == 0) return;
    tester.rumblePhase = 0;
    OrbisPadVibeParam vibe = { 0, 0 };
    for (int i = 0; i < 4; i++) {
        if (padHandles[i] >= 0) scePadSetVibration(padHandles[i], &vibe);
    }
    send_vibe_to_daemon(0, 0);
}

// Checks if the OneFamily payload is running and explains what to do when it is not. With showNow the last result is
// shown first. Returns false when the user wants to exit.
static bool run_health_page(UI* ui, Scene2D* scene, int padHandles[4], int userId, HealthReport& report, bool showNow) {
    PadInput input;
    HealthCheck check;
    bool checking = !showNow, close = false, exitApp = false;
    int checkFrames = 0;
    if (checking) check.start();

    for (int frame = 0; !close; frame++) {
        if (frame % 30 == 0) refresh_pad_handles(padHandles, userId);
        PadSample pads[4];
        read_pads(padHandles, pads);
        input.update(pads, false);

        if (input.pressed & (ORBIS_PAD_BUTTON_OPTIONS | ORBIS_PAD_BUTTON_CIRCLE)) {
            close = exitApp = true;
        } else if (checking) {
            checkFrames++;
            if (check.step()) {
                checking = false;
                report = check.report;
                close = report.state == HEALTH_RUNNING;
            }
        } else if (input.pressed & ORBIS_PAD_BUTTON_CROSS) {
            close = true;
        } else if (input.pressed & ORBIS_PAD_BUTTON_TRIANGLE) {
            checking = true;
            checkFrames = 0;
            check.start();
        }

        if (checking) ui->render_checking(scene, checkFrames);
        else if (!close) ui->render_health(scene, report);
        if (close) break; // the next page draws this frame
        scene->SubmitFlip(frame);
        scene->FrameWait(frame);
        scene->FrameBufferSwap();
    }
    ui->set_health(report);
    return !exitApp;
}

// The measurement and the vibration belong to the controller they started with
static void show_slot(const int padHandles[4], TesterState& tester, int slot) {
    if (slot == tester.selectedSlot) return;
    tester.selectedSlot = slot;
    tester.calib.active = tester.calib.completed = false;
    stop_vibration(padHandles, tester);
}

int main() {
    setvbuf(stdout, NULL, _IONBF, 0);

    // Initialize 2D Graphics (1920x1080 @ 60 Hz)
    Scene2D* scene = new Scene2D(1920, 1080, 4);
    if (!scene->Init(0xC000000, 2)) {
        return -1;
    }

    // Initialize Config Manager
    // NOTE: If /data/onefamily/onefamily.ini does not exist,
    // configMgr.load() automatically creates it with all default settings!
    ConfigManager configMgr;
    configMgr.load();

    // Initialize UI
    UI* ui = new UI();
    if (!ui->init(scene)) {
        return -1;
    }

    // Initialize Controller via OpenOrbis scePad
    scePadInit();
    int userId = -1;
    OrbisUserServiceInitializeParams uParam;
    uParam.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&uParam);
    sceUserServiceGetInitialUser(&userId);

    // Standard handles for up to 4 player controller slots
    int padHandles[4];
    for (int i = 0; i < 4; i++) padHandles[i] = -1;
    refresh_pad_handles(padHandles, userId);

    // Check if First-Launch Setup Wizard or Payload Update is required
    bool isInstalled = Installer::isInstalled();
    bool isUpToDate = Installer::isPayloadUpToDate();

    if (!isInstalled || !isUpToDate) {
        bool isUpdate = isInstalled && !isUpToDate;
        InstallResult res = Installer::runInstallation(isUpdate);

        int wizardFrames = 0;
        PadInput wizardInput;

        for (;;) {
            if (wizardFrames % 30 == 0) refresh_pad_handles(padHandles, userId);
            PadSample pads[4];
            read_pads(padHandles, pads);
            wizardInput.update(pads, false);

            // Exit on CROSS, CIRCLE, or OPTIONS
            if (wizardInput.pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_OPTIONS)) {
                break;
            }

            ui->render_wizard(scene, res, wizardFrames);

            scene->SubmitFlip(wizardFrames);
            scene->FrameWait(wizardFrames);
            scene->FrameBufferSwap();
            wizardFrames++;
        }

        for (int i = 0; i < 4; i++) {
            if (padHandles[i] >= 0) {
                scePadClose(padHandles[i]);
            }
        }
        sceSystemServiceLoadExec("exit", NULL);
        exit(0);
        return 0;
    }

    int currentTabId = TAB_SETTINGS;
    int selectedCard = 0;
    int dsSelectedCard = 0;
    int toastFrames = 0;
    std::string toastText = "Settings saved to /data/onefamily/onefamily.ini";
    int frameID = 0;
    PadInput input;
    TesterState tester;
    int testSlotMissingFrames = 0;

    HidStatus hidStatus;
    HidProfile::read_status(hidStatus);
    bool hidMissedOnce = false;
    HidProfile hidProfile;
    bool hidLoaded = false;
    uint16_t hidLoadedVid = 0, hidLoadedPid = 0;
    int remapSelectedRow = 0;
    bool remapTestMode = false;

    // Start background check for online PKG updates
    PkgUpdater& updater = PkgUpdater::instance();
    updater.start_check();
    UpdaterState lastUpdaterState = UPDATER_IDLE;

    HealthReport health;
    bool running = run_health_page(ui, scene, padHandles, userId, health, false);

    // Main Interaction Loop
    while (running) {
        // Periodically refresh controller handles to support dynamic reconnects and multi-user login
        if (frameID % 30 == 0) {
            refresh_pad_handles(padHandles, userId);
        }

        PadSample pads[4];
        read_pads(padHandles, pads);
        input.update(pads, !remapTestMode && !tester.testMode);
        uint32_t justPressed = input.nav;

        // The Input Tester shows the controller that was used last. The D-pad can choose another one: it stays
        // until somebody else presses something. Tests in progress keep their controller.
        for (int i = 0; i < 4; i++) tester.slotConnected[i] = pads[i].connected;
        if (currentTabId != TAB_TESTER) {
            show_slot(padHandles, tester, input.activeSlot);
        } else if (tester.testMode) {
            // Without its controller the test mode would lock the app
            testSlotMissingFrames = tester.slotConnected[tester.selectedSlot] ? 0 : testSlotMissingFrames + 1;
            if (testSlotMissingFrames > 120) tester.testMode = false;
        } else if (!tester.slotConnected[tester.selectedSlot] ||
                   (input.slotChanged && !tester.calib.active && tester.rumbleFrames == 0)) {
            show_slot(padHandles, tester, input.activeSlot);
        }

        // Poll HID controller status every 20 frames (~3 Hz). One failed read (the daemon may be writing the
        // file) must not close the page in use.
        if (frameID % 20 == 0) {
            HidStatus fresh = hidStatus;
            HidProfile::read_status(fresh);
            hidMissedOnce = !fresh.connected && hidStatus.connected && !hidMissedOnce;
            if (!hidMissedOnce) hidStatus = fresh;
        }
        bool isHidType = (hidStatus.type == "generic_hid" ||
                          hidStatus.type == "Generic HID Gamepad" ||
                          hidStatus.type.find("hid") != std::string::npos ||
                          hidStatus.type.find("HID") != std::string::npos);
        bool hasHid = (hidStatus.connected && isHidType);
        bool hasDualSense = (hidStatus.connected && (hidStatus.type == "dualsense_bt" || hidStatus.type == "dualsense" || (hidStatus.vid == 0x054C && (hidStatus.pid == 0x0CE6 || hidStatus.pid == 0x0DF2))));

        // Another HID controller may take the place of the first one: never edit or save the wrong profile
        if (hasHid && (!hidLoaded || hidStatus.vid != hidLoadedVid || hidStatus.pid != hidLoadedPid)) {
            hidLoadedVid = hidStatus.vid;
            hidLoadedPid = hidStatus.pid;
            hidProfile.load(hidStatus.vid, hidStatus.pid, hidStatus.nbuttons);
            hidLoaded = true;
        } else if (!hasHid) {
            hidLoaded = false;
        }

        // Dynamically build active tab list
        std::vector<int> activeTabs;
        activeTabs.push_back(TAB_SETTINGS);
        activeTabs.push_back(TAB_TESTER);
        if (hasDualSense) {
            activeTabs.push_back(TAB_DUALSENSE);
        }
        if (hasHid) {
            activeTabs.push_back(TAB_REMAP_HID);
        }
        activeTabs.push_back(TAB_INFO);

        // Stay on the same page when another one appears or goes away
        int numTabs = (int)activeTabs.size(), activeTabIndex = numTabs - 1;
        for (int i = 0; i < numTabs; i++) {
            if (activeTabs[i] == currentTabId) activeTabIndex = i;
        }
        currentTabId = activeTabs[activeTabIndex];

        AppConfig& cfg = configMgr.getConfig();

        // In Test Mode no button controls the app, only R3 below
        if (!remapTestMode && !tester.testMode) {
            // OPTIONS exits everywhere. CIRCLE too, except on the pages made for trying and mapping buttons.
            bool buttonPage = currentTabId == TAB_TESTER || currentTabId == TAB_REMAP_HID;
            if ((justPressed & ORBIS_PAD_BUTTON_OPTIONS) || ((justPressed & ORBIS_PAD_BUTTON_CIRCLE) && !buttonPage)) {
                break;
            }

            // Tab switching. Other buttons of the same frame were meant for the old page.
            int step = ((justPressed & ORBIS_PAD_BUTTON_R1) ? 1 : 0) - ((justPressed & ORBIS_PAD_BUTTON_L1) ? 1 : 0);
            if (step != 0) {
                currentTabId = activeTabs[(activeTabIndex + step + numTabs) % numTabs];
                justPressed = 0;
            }
        }

        if (currentTabId != TAB_REMAP_HID) {
            remapTestMode = false;
        }
        if (currentTabId != TAB_TESTER) {
            tester.testMode = false;
            tester.calib.active = false;
            stop_vibration(padHandles, tester);
        }

        if (currentTabId == TAB_SETTINGS) {
            const int TOTAL_CARDS = 8;

            // Navigate Cards in Settings
            if (justPressed & ORBIS_PAD_BUTTON_UP) {
                selectedCard = (selectedCard + TOTAL_CARDS - 1) % TOTAL_CARDS;
            }
            if (justPressed & ORBIS_PAD_BUTTON_DOWN) {
                selectedCard = (selectedCard + 1) % TOTAL_CARDS;
            }

            // Value changes (LEFT)
            if (justPressed & ORBIS_PAD_BUTTON_LEFT) {
                bool changed = false;
                if (selectedCard == 0) {
                    if (cfg.deadzone_index > 0) { cfg.deadzone_index--; changed = true; }
                } else if (selectedCard == 1) {
                    if (cfg.trigger_index > 0) { cfg.trigger_index--; changed = true; }
                } else if (selectedCard == 2) {
                    cfg.swap_index ^= 1; changed = true;
                } else if (selectedCard == 3) {
                    cfg.rumble_index ^= 1; changed = true;
                } else if (selectedCard == 4) {
                    cfg.switch_index ^= 1; changed = true;
                } else if (selectedCard == 5) {
                    cfg.notifications_index ^= 1; changed = true;
                } else if (selectedCard == 6) {
                    cfg.back_button_index ^= 1; changed = true;
                } else if (selectedCard == 7) {
                    if (cfg.combo_modifier_index > 0) { cfg.combo_modifier_index--; changed = true; }
                }
                if (changed) {
                    configMgr.save();
                    notify_daemon_reload();
                }
            }

            // Value changes (RIGHT)
            if (justPressed & ORBIS_PAD_BUTTON_RIGHT) {
                bool changed = false;
                if (selectedCard == 0) {
                    if (cfg.deadzone_index < (int)ConfigManager::DEADZONE_OPTIONS.size() - 1) {
                        cfg.deadzone_index++; changed = true;
                    }
                } else if (selectedCard == 1) {
                    if (cfg.trigger_index < (int)ConfigManager::TRIGGER_OPTIONS.size() - 1) {
                        cfg.trigger_index++; changed = true;
                    }
                } else if (selectedCard == 2) {
                    cfg.swap_index ^= 1; changed = true;
                } else if (selectedCard == 3) {
                    cfg.rumble_index ^= 1; changed = true;
                } else if (selectedCard == 4) {
                    cfg.switch_index ^= 1; changed = true;
                } else if (selectedCard == 5) {
                    cfg.notifications_index ^= 1; changed = true;
                } else if (selectedCard == 6) {
                    cfg.back_button_index ^= 1; changed = true;
                } else if (selectedCard == 7) {
                    if (cfg.combo_modifier_index < (int)ConfigManager::COMBO_MODIFIER_OPTIONS.size() - 1) {
                        cfg.combo_modifier_index++; changed = true;
                    }
                }
                if (changed) {
                    configMgr.save();
                    notify_daemon_reload();
                }
            }

            // Save on CROSS (X)
            if (justPressed & ORBIS_PAD_BUTTON_CROSS) {
                if (configMgr.save()) {
                    notify_daemon_reload();
                    toastText = "Settings saved & active!";
                    toastFrames = 180; // ~3 seconds toast feedback
                }
            }
        } else if (currentTabId == TAB_TESTER) {
            // --- TESTER & CALIBRATION TAB ---
            // R3 enters the isolated Test Mode, a long press leaves it
            if (justPressed != 0 || tester.testMode) {
                if (update_test_mode(tester.testMode, tester.leaveFrames, input)) {
                    // Pressing buttons moves the sticks: do not measure them now
                    tester.calib.active = false;
                    stop_vibration(padHandles, tester);
                    testSlotMissingFrames = 0;
                    justPressed = 0;
                }
            }

            if (!tester.testMode) {
                // D-Pad Left / Right: Switch controller slot under test (do NOT use L2/R2 so triggers can be tested freely)
                // Issue #132: the left stick also emulates the D-Pad, so rotating it flashed slots 2 and 4.
                // Only the real D-Pad switches, and only between connected slots.
                int slotStep = 0;
                if (justPressed == 0 || tester.calib.active) slotStep = 0; // the page was just opened, or busy
                else if (input.pressed & ORBIS_PAD_BUTTON_LEFT) slotStep = 3;
                else if (input.pressed & ORBIS_PAD_BUTTON_RIGHT) slotStep = 1;
                for (int n = 1; slotStep != 0 && n < 4; n++) {
                    int next = (tester.selectedSlot + slotStep * n) % 4;
                    if (tester.slotConnected[next]) {
                        show_slot(padHandles, tester, next);
                        break;
                    }
                }

                // Square: Start Vibration Test (not during the drift check: the motors move the sticks)
                if ((justPressed & ORBIS_PAD_BUTTON_SQUARE) && !tester.calib.active) {
                    tester.rumbleFrames = 180; // 3 seconds
                }

                // Triangle: Start Drift Auto-Calibration
                if (justPressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    stop_vibration(padHandles, tester);
                    tester.calib.active = true;
                    tester.calib.completed = false;
                    tester.calib.currentFrame = 0;
                    tester.calib.maxNoise = 0;
                }

                // Cross: Apply suggested deadzone if calibration completed
                if (justPressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (tester.calib.completed) {
                        cfg.deadzone_index = tester.calib.suggestedIndex;
                        if (configMgr.save()) {
                            notify_daemon_reload();
                            toastText = "Deadzone auto-calibrated & saved!";
                            toastFrames = 180;
                        }
                        tester.calib.completed = false;
                    }
                }
            }

            const OrbisPadData& padData = pads[tester.selectedSlot].data;

            // Real-time processing for Rumble Test
            if (tester.rumbleFrames > 0) {
                tester.rumbleFrames--;
                OrbisPadVibeParam vibe;
                if (tester.rumbleFrames > 120) {
                    // Phase 1: Left heavy motor
                    tester.rumblePhase = 1;
                    vibe.lgMotor = 255;
                    vibe.smMotor = 0;
                } else if (tester.rumbleFrames > 60) {
                    // Phase 2: Right light motor
                    tester.rumblePhase = 2;
                    vibe.lgMotor = 0;
                    vibe.smMotor = 255;
                } else {
                    // Phase 3: Both motors
                    tester.rumblePhase = 3;
                    vibe.lgMotor = 255;
                    vibe.smMotor = 255;
                }
                int activeHandle = padHandles[tester.selectedSlot];
                if (activeHandle >= 0) scePadSetVibration(activeHandle, &vibe);
                send_vibe_to_daemon(vibe.lgMotor, vibe.smMotor);
            } else {
                stop_vibration(padHandles, tester);
            }

            // Real-time processing for Drift Calibration
            if (tester.calib.active) {
                int devLX = abs((int)padData.leftStick.x - 128);
                int devLY = abs((int)padData.leftStick.y - 128);
                int devRX = abs((int)padData.rightStick.x - 128);
                int devRY = abs((int)padData.rightStick.y - 128);

                if (devLX > tester.calib.maxNoise) tester.calib.maxNoise = devLX;
                if (devLY > tester.calib.maxNoise) tester.calib.maxNoise = devLY;
                if (devRX > tester.calib.maxNoise) tester.calib.maxNoise = devRX;
                if (devRY > tester.calib.maxNoise) tester.calib.maxNoise = devRY;

                tester.calib.currentFrame++;
                if (tester.calib.currentFrame >= tester.calib.totalFrames) {
                    tester.calib.active = false;
                    tester.calib.completed = true;

                    // Find smallest deadzone >= (maxNoise + 2) in DEADZONE_VALUES
                    // The daemon has already applied the current deadzone: with no movement left, the current
                    // value is enough (a lower one could bring the drift back). Otherwise undo its scaling.
                    int activeDz = cfg.deadzone_raw >= 0 ? cfg.deadzone_raw : ConfigManager::DEADZONE_VALUES[cfg.deadzone_index];
                    int needed = activeDz;
                    if (tester.calib.maxNoise > 0) {
                        needed = activeDz + (tester.calib.maxNoise * (127 - activeDz) + 126) / 127 + 2;
                    }
                    int bestIdx = 0;
                    for (size_t i = 0; i < ConfigManager::DEADZONE_VALUES.size(); i++) {
                        if (ConfigManager::DEADZONE_VALUES[i] >= needed) {
                            bestIdx = (int)i;
                            break;
                        }
                        bestIdx = (int)i;
                    }
                    tester.calib.suggestedIndex = bestIdx;
                }
            }
        } else if (currentTabId == TAB_DUALSENSE && hasDualSense) {
            // --- DUALSENSE MANAGEMENT TAB ---
            const int TOTAL_DS_CARDS = 9;
            if (justPressed & ORBIS_PAD_BUTTON_UP) {
                dsSelectedCard = (dsSelectedCard + TOTAL_DS_CARDS - 1) % TOTAL_DS_CARDS;
            }
            if (justPressed & ORBIS_PAD_BUTTON_DOWN) {
                dsSelectedCard = (dsSelectedCard + 1) % TOTAL_DS_CARDS;
            }

            // Value changes (LEFT)
            if (justPressed & ORBIS_PAD_BUTTON_LEFT) {
                bool dsChanged = false;
                if (dsSelectedCard == 0) {
                    if (cfg.ds_lightbar_mode > 0) { cfg.ds_lightbar_mode--; dsChanged = true; }
                } else if (dsSelectedCard == 1) {
                    if (cfg.ds_lightbar_color > 0) { cfg.ds_lightbar_color--; dsChanged = true; }
                } else if (dsSelectedCard == 2) {
                    if (cfg.ds_brightness > 0) { cfg.ds_brightness--; dsChanged = true; }
                } else if (dsSelectedCard == 3) {
                    if (cfg.ds_trigger_mode > 0) { cfg.ds_trigger_mode--; dsChanged = true; }
                } else if (dsSelectedCard == 4) {
                    if (cfg.ds_trigger_target > 0) { cfg.ds_trigger_target--; dsChanged = true; }
                } else if (dsSelectedCard == 5) {
                    if (cfg.ds_player_leds > 0) { cfg.ds_player_leds--; dsChanged = true; }
                } else if (dsSelectedCard == 6) {
                    if (cfg.ds_speaker_volume >= 5) {
                        cfg.ds_speaker_volume -= 5;
                    } else {
                        cfg.ds_speaker_volume = 0;
                    }
                    dsChanged = true;
                } else if (dsSelectedCard == 7) {
                    cfg.ds_mute_action ^= 1; dsChanged = true;
                } else if (dsSelectedCard == 8) {
                    if (cfg.ds_bt_mode > 0) { cfg.ds_bt_mode--; dsChanged = true; }
                }
                if (dsChanged) {
                    configMgr.save();
                    notify_daemon_reload();
                }
            }

            // Value changes (RIGHT)
            if (justPressed & ORBIS_PAD_BUTTON_RIGHT) {
                bool dsChanged = false;
                if (dsSelectedCard == 0) {
                    if (cfg.ds_lightbar_mode < (int)ConfigManager::DS_LIGHTBAR_OPTIONS.size() - 1) {
                        cfg.ds_lightbar_mode++; dsChanged = true;
                    }
                } else if (dsSelectedCard == 1) {
                    if (cfg.ds_lightbar_color < (int)ConfigManager::DS_COLOR_OPTIONS.size() - 1) {
                        cfg.ds_lightbar_color++; dsChanged = true;
                    }
                } else if (dsSelectedCard == 2) {
                    if (cfg.ds_brightness < (int)ConfigManager::DS_BRIGHTNESS_OPTIONS.size() - 1) {
                        cfg.ds_brightness++; dsChanged = true;
                    }
                } else if (dsSelectedCard == 3) {
                    if (cfg.ds_trigger_mode < (int)ConfigManager::DS_TRIGGER_OPTIONS.size() - 1) {
                        cfg.ds_trigger_mode++; dsChanged = true;
                    }
                } else if (dsSelectedCard == 4) {
                    if (cfg.ds_trigger_target < (int)ConfigManager::DS_TRIGGER_TARGET_OPTIONS.size() - 1) {
                        cfg.ds_trigger_target++; dsChanged = true;
                    }
                } else if (dsSelectedCard == 5) {
                    if (cfg.ds_player_leds < (int)ConfigManager::DS_PLAYER_LEDS_OPTIONS.size() - 1) {
                        cfg.ds_player_leds++; dsChanged = true;
                    }
                } else if (dsSelectedCard == 6) {
                    if (cfg.ds_speaker_volume <= 95) {
                        cfg.ds_speaker_volume += 5;
                    } else {
                        cfg.ds_speaker_volume = 100;
                    }
                    dsChanged = true;
                } else if (dsSelectedCard == 7) {
                    cfg.ds_mute_action ^= 1; dsChanged = true;
                } else if (dsSelectedCard == 8) {
                    if (cfg.ds_bt_mode < (int)ConfigManager::DS_BT_MODE_OPTIONS.size() - 1) {
                        cfg.ds_bt_mode++; dsChanged = true;
                    }
                }
                if (dsChanged) {
                    configMgr.save();
                    notify_daemon_reload();
                }
            }

            // Toggle Mute on SQUARE when on Speaker Volume card
            if ((justPressed & ORBIS_PAD_BUTTON_SQUARE) && dsSelectedCard == 6) {
                if (cfg.ds_speaker_volume > 0) {
                    cfg.ds_speaker_volume = 0;
                } else {
                    cfg.ds_speaker_volume = 80;
                }
                configMgr.save();
                notify_daemon_reload();
            }

            // Save on CROSS (X)
            if (justPressed & ORBIS_PAD_BUTTON_CROSS) {
                if (configMgr.save()) {
                    notify_daemon_reload();
                    toastText = "DualSense settings saved & active!";
                    toastFrames = 180;
                }
            }
        } else if (currentTabId == TAB_REMAP_HID && hasHid) {
            // --- REMAP HID TAB ---
            // R3 enters Test Mode, a long press goes back to Edit Mode
            if ((justPressed != 0 || remapTestMode) && update_test_mode(remapTestMode, tester.leaveFrames, input)) {
                justPressed = 0;
            }

            if (!remapTestMode) {
                if (justPressed & ORBIS_PAD_BUTTON_UP) {
                    remapSelectedRow = (remapSelectedRow + ACT_COUNT - 1) % ACT_COUNT;
                }
                if (justPressed & ORBIS_PAD_BUTTON_DOWN) {
                    remapSelectedRow = (remapSelectedRow + 1) % ACT_COUNT;
                }
                if (justPressed & ORBIS_PAD_BUTTON_LEFT) {
                    hidProfile.cycle_button(remapSelectedRow, -1);
                }
                if (justPressed & ORBIS_PAD_BUTTON_RIGHT) {
                    hidProfile.cycle_button(remapSelectedRow, 1);
                }
                if (justPressed & ORBIS_PAD_BUTTON_CROSS) {
                    if (hidProfile.save(hidStatus.vid, hidStatus.pid, hidStatus.name)) {
                        toastText = "Profile saved & active!";
                        toastFrames = 180;
                    }
                }
                if (justPressed & ORBIS_PAD_BUTTON_SQUARE) {
                    hidProfile.reset_defaults(hidStatus.nbuttons);
                    toastText = "Defaults restored (press X to save)";
                    toastFrames = 180;
                }
                if (justPressed & ORBIS_PAD_BUTTON_TRIANGLE) {
                    hidProfile.load(hidStatus.vid, hidStatus.pid, hidStatus.nbuttons);
                    toastText = "Profile reloaded from disk";
                    toastFrames = 180;
                }
            }
        } else {
            // In Info tab: TRIANGLE triggers PKG download if update is available
            if ((justPressed & ORBIS_PAD_BUTTON_TRIANGLE) && updater.get_state() == UPDATER_UPDATE_AVAILABLE) {
                updater.start_download();
                toastText = "Download started: onefamily_companion.pkg -> /data/pkg/";
                toastFrames = 180;
            }

            // In Info tab: SQUARE re-runs installation & ensures files/autoboot are up-to-date
            if (justPressed & ORBIS_PAD_BUTTON_SQUARE) {
                InstallResult reinstall = Installer::runInstallation();
                bool reinstalled = reinstall.payloadCopied && reinstall.autobootConfigured;
                toastText = reinstalled ? "OneFamily reinstalled to /data/payloads/onefamily.bin"
                                        : "Reinstall failed: " + reinstall.detailMessage;
                toastFrames = 180;
            }

            // In Info tab: CROSS explains why OneFamily is not running. Otherwise CROSS or LEFT returns to Settings
            if ((justPressed & ORBIS_PAD_BUTTON_CROSS) && health.state != HEALTH_RUNNING) {
                running = run_health_page(ui, scene, padHandles, userId, health, true);
                input = PadInput();
                if (!running) break;
            } else if ((justPressed & ORBIS_PAD_BUTTON_CROSS) || (justPressed & ORBIS_PAD_BUTTON_LEFT)) {
                currentTabId = TAB_SETTINGS;
            }
        }

        // Auto-notify user as soon as an online update is detected
        UpdaterState curUpState = updater.get_state();
        if (lastUpdaterState != UPDATER_UPDATE_AVAILABLE && curUpState == UPDATER_UPDATE_AVAILABLE) {
            toastText = "Update available: " + updater.get_latest_version() + "! Press L1/R1 to visit Info";
            toastFrames = 240; // ~4s notification toast
        }
        lastUpdaterState = curUpState;

        if (toastFrames > 0) {
            toastFrames--;
        }

        // Render UI
        ui->render(scene, cfg, currentTabId, selectedCard, toastFrames, pads[tester.selectedSlot].data, tester, toastText.c_str(),
                   hasHid, &hidStatus, &hidProfile, remapSelectedRow, remapTestMode, &updater,
                   hasDualSense, dsSelectedCard);

        // Flip & VSync
        scene->SubmitFlip(frameID);
        scene->FrameWait(frameID);
        scene->FrameBufferSwap();
        frameID++;
    }

    for (int i = 0; i < 4; i++) {
        if (padHandles[i] >= 0) {
            OrbisPadVibeParam vibe = { 0, 0 };
            scePadSetVibration(padHandles[i], &vibe);
            scePadClose(padHandles[i]);
        }
    }
    send_vibe_to_daemon(0, 0);

    // Gracefully exit back to PS4 shell without CE-34878-0
    sceSystemServiceLoadExec("exit", NULL);
    exit(0);

    return 0;
}
