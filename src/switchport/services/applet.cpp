#include "switchport/services/applet.h"

#include "switchport/services/settings.h"

#include <lucent/log.h>

#include <deque>

namespace switchport::services {

namespace {

inline constexpr Result kNoMessage{128, 3};
inline constexpr Result kNoData{128, 2};
/// The program draws to a layer of its own.
inline constexpr Result kNotShared{114, 3};
inline constexpr std::uint8_t kInFocus = 1;
inline constexpr std::uint8_t kDocked = 1;
inline constexpr std::uint32_t kBoostMode = 1;
inline constexpr std::uint32_t kNormalConfiguration = 0x00020003;
inline constexpr std::uint32_t kBoostConfiguration = 0x00010001;

/// A command that hands out an event which never fires.
ipc::Service::Handler quiet_event() {
    return [event = std::make_shared<kernel::Event>()](ipc::Request& request) {
        request.copy_handle(event);
        return kSuccess;
    };
}

class Storage final : public ipc::Service {
public:
    explicit Storage(std::vector<std::uint8_t> bytes) : Service("IStorage"), bytes(std::move(bytes)) {
        on(0, "Open", [this](ipc::Request& request) {
            request.move_object(std::make_shared<Accessor>(std::static_pointer_cast<Storage>(shared_from_this())));
            return kSuccess;
        });
    }

    std::vector<std::uint8_t> bytes;

private:
    class Accessor final : public ipc::Service {
    public:
        explicit Accessor(const std::shared_ptr<Storage>& storage) : Service("IStorageAccessor") {
            answer(0, "GetSize", static_cast<std::uint64_t>(storage->bytes.size()));
            on(10, "Write", [storage](ipc::Request& request) {
                const auto offset = request.in<std::uint64_t>();
                const auto source = request.input();
                if (offset > storage->bytes.size() || source.size() > storage->bytes.size() - offset) {
                    return kOutOfBounds;
                }
                std::ranges::copy(source, storage->bytes.begin() + static_cast<std::ptrdiff_t>(offset));
                return kSuccess;
            });
            on(11, "Read", [storage](ipc::Request& request) {
                const auto offset = request.in<std::uint64_t>();
                const auto target = request.output();
                if (offset > storage->bytes.size() || target.size() > storage->bytes.size() - offset) {
                    return kOutOfBounds;
                }
                std::copy_n(storage->bytes.begin() + static_cast<std::ptrdiff_t>(offset), target.size(), target.begin());
                return kSuccess;
            });
        }

    private:
        static constexpr Result kOutOfBounds{128, 503};
    };
};

template <typename Value> std::shared_ptr<Storage> storage_of(const Value& value) {
    std::vector<std::uint8_t> bytes(sizeof(Value));
    std::memcpy(bytes.data(), &value, sizeof(Value));
    return std::make_shared<Storage>(std::move(bytes));
}

/// A system dialog that answers at once, as if the player had confirmed it.
class LibraryApplet final : public ipc::Service {
public:
    explicit LibraryApplet(std::uint32_t id) : Service("ILibraryAppletAccessor"), id_(id), finished_(std::make_shared<kernel::Event>()) {
        on(0, "GetAppletStateChangedEvent", [this](ipc::Request& request) {
            request.copy_handle(finished_);
            return kSuccess;
        });
        answer(1, "IsCompleted", std::uint8_t{1});
        on(10, "Start", [this](ipc::Request& request) {
            finish();
            request.process.scheduler().signal(*finished_);
            return kSuccess;
        });
        accept(20, "RequestExit");
        accept(25, "Terminate");
        accept(30, "GetResult");
        accept(50, "SetOutOfFocusApplicationSuspendingEnabled");
        accept(60, "PresetLibraryAppletGpuTimeSliceZero");
        accept(100, "PushInData");
        on(101, "PopOutData", [this](ipc::Request& request) {
            if (answers_.empty()) {
                return kNoData;
            }
            request.move_object(answers_.front());
            answers_.pop_front();
            return kSuccess;
        });
        accept(103, "PushInteractiveInData");
        on(104, "PopInteractiveOutData", [](ipc::Request&) { return kNoData; });
        on(105, "GetPopOutDataEvent", [this](ipc::Request& request) {
            request.copy_handle(finished_);
            return kSuccess;
        });
        on(106, "GetPopInteractiveOutDataEvent", quiet_event());
        answer(110, "NeedsToExitProcess", std::uint8_t{0});
    }

private:
    enum Id : std::uint32_t { kController = 0x0C, kPlayerSelect = 0x10 };

    void finish() {
        lucent::info("services", "system dialog {:#x} answered for the player", id_);
        if (id_ == kController) {
            struct ControllerAnswer {
                std::int8_t players = 1;
                std::array<std::uint8_t, 3> padding{};
                std::uint32_t selected_player = 0;
                std::uint32_t result = 0;
            };
            answers_.push_back(storage_of(ControllerAnswer{}));
        } else if (id_ == kPlayerSelect) {
            struct PlayerAnswer {
                std::uint64_t result = 0;
                UserId user;
            };
            answers_.push_back(storage_of(PlayerAnswer{}));
        }
    }

    std::uint32_t id_;
    std::shared_ptr<kernel::Event> finished_;
    std::deque<std::shared_ptr<Storage>> answers_;
};

class LibraryAppletCreator final : public ipc::Service {
public:
    LibraryAppletCreator() : Service("ILibraryAppletCreator") {
        on(0, "CreateLibraryApplet", [](ipc::Request& request) {
            request.move_object(std::make_shared<LibraryApplet>(request.in<std::uint32_t>()));
            return kSuccess;
        });
        on(10, "CreateStorage", [](ipc::Request& request) {
            request.move_object(std::make_shared<Storage>(std::vector<std::uint8_t>(request.in<std::uint64_t>())));
            return kSuccess;
        });
        on(11, "CreateTransferMemoryStorage", [](ipc::Request& request) {
            (void)request.in<std::uint8_t>();
            request.move_object(std::make_shared<Storage>(std::vector<std::uint8_t>(request.in<std::uint64_t>())));
            return kSuccess;
        });
    }
};

class CommonState final : public ipc::Service {
public:
    explicit CommonState(const SystemOptions& options) : Service("ICommonStateGetter"), message_(std::make_shared<kernel::Event>()) {
        on(0, "GetEventHandle", [this](ipc::Request& request) {
            if (!messages_.empty()) {
                request.process.scheduler().signal(*message_);
            }
            request.copy_handle(message_);
            return kSuccess;
        });
        on(1, "ReceiveMessage", [this](ipc::Request& request) {
            if (messages_.empty()) {
                return kNoMessage;
            }
            request.out(messages_.front());
            messages_.pop_front();
            if (messages_.empty()) {
                request.process.scheduler().clear(*message_);
            }
            return kSuccess;
        });
        answer(5, "GetOperationMode", kDocked);
        answer(6, "GetPerformanceMode", kBoostMode);
        answer(8, "GetBootMode", std::uint8_t{0});
        answer(9, "GetCurrentFocusState", kInFocus);
        accept(10, "RequestToAcquireSleepLock");
        on(13, "GetAcquiredSleepLockEvent", quiet_event());
        answer(50, "IsVrModeEnabled", std::uint8_t{0});
        accept(51, "SetVrModeEnabled");
        accept(52, "SetLcdBacklighOffEnabled");
        answer(60, "GetDefaultDisplayResolution", options.display_width, options.display_height);
        on(61, "GetDefaultDisplayResolutionChangeEvent", quiet_event());
        answer(62, "GetHdcpAuthenticationState", std::uint32_t{0});
        accept(66, "SetCpuBoostMode");
        answer(91, "GetCurrentPerformanceConfiguration", kBoostConfiguration);
        answer(300, "GetSettingsPlatformRegion", std::uint8_t{1});
        accept(900, "SetRequestExitToLibraryAppletAtExecuteNextProgramEnabled");
    }

private:
    enum Message : std::uint32_t { kFocusChanged = 15 };

    std::shared_ptr<kernel::Event> message_;
    std::deque<std::uint32_t> messages_ = {kFocusChanged};
};

class SelfController final : public ipc::Service {
public:
    SelfController() : Service("ISelfController") {
        on(0, "Exit", [](ipc::Request& request) {
            request.process.stop();
            return kSuccess;
        });
        accept(1, "LockExit");
        accept(2, "UnlockExit");
        accept(3, "EnterFatalSection");
        accept(4, "LeaveFatalSection");
        on(9, "GetLibraryAppletLaunchableEvent", [](ipc::Request& request) {
            auto event = std::make_shared<kernel::Event>();
            request.process.scheduler().signal(*event);
            request.copy_handle(std::move(event));
            return kSuccess;
        });
        accept(10, "SetScreenShotPermission");
        accept(11, "SetOperationModeChangedNotification");
        accept(12, "SetPerformanceModeChangedNotification");
        accept(13, "SetFocusHandlingMode");
        accept(14, "SetRestartMessageEnabled");
        accept(16, "SetOutOfFocusSuspendingEnabled");
        accept(19, "SetAlbumImageOrientation");
        answer(40, "CreateManagedDisplayLayer", std::uint64_t{1});
        on(41, "IsSystemBufferSharingEnabled", [](ipc::Request&) { return kNotShared; });
        answer(44, "CreateManagedDisplaySeparableLayer", std::uint64_t{1}, std::uint64_t{0});
        accept(51, "ApproveToDisplay");
        accept(60, "OverrideAutoSleepTimeAndDimmingTime");
        accept(61, "SetMediaPlaybackState");
        accept(64, "SetInputDetectionSourceSet");
        answer(67, "IsIlluminanceAvailable", std::uint8_t{0});
        accept(110, "SetApplicationAlbumUserData");
        accept(120, "SaveCurrentScreenshot");
        accept(50, "SetHandlesRequestToDisplay");
        accept(62, "SetIdleTimeDetectionExtension");
        answer(63, "GetIdleTimeDetectionExtension", std::uint32_t{0});
        accept(65, "ReportUserIsActive");
        accept(68, "SetAutoSleepDisabled");
        answer(69, "IsAutoSleepDisabled", std::uint8_t{0});
        accept(80, "SetWirelessPriorityMode");
        answer(90, "GetAccumulatedSuspendedTickValue", std::uint64_t{0});
        on(91, "GetAccumulatedSuspendedTickChangedEvent", quiet_event());
        accept(100, "SetAlbumImageTakenNotificationEnabled");
        accept(130, "SetRecordVolumeMuted");
    }
};

class WindowController final : public ipc::Service {
public:
    WindowController() : Service("IWindowController") {
        answer(1, "GetAppletResourceUserId", std::uint64_t{0x51});
        accept(10, "AcquireForegroundRights");
    }
};

class AudioController final : public ipc::Service {
public:
    AudioController() : Service("IAudioController") {
        accept(0, "SetExpectedMasterVolume");
        answer(1, "GetMainAppletExpectedMasterVolume", 1.0F);
        answer(2, "GetLibraryAppletExpectedMasterVolume", 1.0F);
        accept(3, "ChangeMainAppletMasterVolume");
        accept(4, "SetTransparentVolumeRate");
    }
};

class DisplayController final : public ipc::Service {
public:
    DisplayController() : Service("IDisplayController") {}
};

class DebugFunctions final : public ipc::Service {
public:
    DebugFunctions() : Service("IDebugFunctions") {}
};

class ApplicationFunctions final : public ipc::Service {
public:
    ApplicationFunctions(const SystemOptions& options, const std::shared_ptr<SaveStore>& saves) : Service("IApplicationFunctions") {
        on(1, "PopLaunchParameter", [](ipc::Request& request) {
            enum Kind : std::uint32_t { kPreselectedUser = 2 };
            if (request.in<std::uint32_t>() != kPreselectedUser) {
                return kNoData;
            }
            struct PreselectedUser {
                std::uint32_t magic = 0xC79497CA;
                std::uint8_t is_selected = 1;
                std::array<std::uint8_t, 3> padding{};
                UserId user;
                std::array<std::uint8_t, 0x70> reserved{};
            };
            static_assert(sizeof(PreselectedUser) == 0x88);
            request.move_object(storage_of(PreselectedUser{}));
            return kSuccess;
        });
        on(20, "EnsureSaveData", [saves](ipc::Request& request) {
            saves->create(SaveKind::Account, 0);
            request.out(std::uint64_t{0});
            return kSuccess;
        });
        answer(21, "GetDesiredLanguage", language_code(options.language));
        accept(22, "SetTerminateResult");
        std::array<char, 0x10> version{};
        options.version.copy(version.data(), version.size() - 1);
        answer(23, "GetDisplayVersion", version);
        answer(25, "ExtendSaveData", std::uint64_t{0});
        answer(26, "GetSaveDataSize", kSaveBytes, kSaveBytes);
        on(27, "CreateCacheStorage", [saves](ipc::Request& request) {
            saves->create(SaveKind::Cache, request.in<std::uint16_t>());
            request.out(std::uint32_t{1});
            request.out(std::uint64_t{0});
            return kSuccess;
        });
        answer(28, "GetSaveDataSizeMax", kSaveBytes, kSaveBytes);
        accept(30, "BeginBlockingHomeButtonShortAndLongPressed");
        accept(31, "EndBlockingHomeButtonShortAndLongPressed");
        accept(32, "BeginBlockingHomeButton");
        accept(33, "EndBlockingHomeButton");
        answer(40, "NotifyRunning", std::uint8_t{1});
        answer(50, "GetPseudoDeviceId", std::array<std::uint64_t, 2>{1, 1});
        accept(60, "SetMediaPlaybackStateForApplication");
        answer(65, "IsGamePlayRecordingSupported", std::uint8_t{0});
        accept(66, "InitializeGamePlayRecording");
        accept(67, "SetGamePlayRecordingState");
        accept(90, "EnableApplicationCrashReport");
        accept(100, "InitializeApplicationCopyrightFrameBuffer");
        accept(101, "SetApplicationCopyrightImage");
        accept(102, "SetApplicationCopyrightVisibility");
        accept(121, "ClearUserChannel");
        answer(123, "GetPreviousProgramIndex", std::int32_t{-1});
        on(130, "GetGpuErrorDetectedSystemEvent", quiet_event());
        on(140, "GetFriendInvitationStorageChannelEvent", quiet_event());
        on(141, "TryPopFromFriendInvitationStorageChannel", [](ipc::Request&) { return kNoData; });
        on(150, "GetNotificationStorageChannelEvent", quiet_event());
        on(160, "GetHealthWarningDisappearedSystemEvent", quiet_event());
        accept(1001, "PrepareForJit");
    }

private:
    static constexpr std::int64_t kSaveBytes = 0x10000000;
};

class ApplicationProxy final : public ipc::Service {
public:
    ApplicationProxy(const SystemOptions& options, const std::shared_ptr<SaveStore>& saves) : Service("IApplicationProxy") {
        open(0, "GetCommonStateGetter", [&options] { return std::make_shared<CommonState>(options); });
        open(1, "GetSelfController", [] { return std::make_shared<SelfController>(); });
        open(2, "GetWindowController", [] { return std::make_shared<WindowController>(); });
        open(3, "GetAudioController", [] { return std::make_shared<AudioController>(); });
        open(4, "GetDisplayController", [] { return std::make_shared<DisplayController>(); });
        open(11, "GetLibraryAppletCreator", [] { return std::make_shared<LibraryAppletCreator>(); });
        open(20, "GetApplicationFunctions", [&options, saves] { return std::make_shared<ApplicationFunctions>(options, saves); });
        open(1000, "GetDebugFunctions", [] { return std::make_shared<DebugFunctions>(); });
    }
};

class ApplicationProxies final : public ipc::Service {
public:
    ApplicationProxies(const SystemOptions& options, const std::shared_ptr<SaveStore>& saves) : Service("appletOE") {
        open(0, "OpenApplicationProxy", [&options, saves] { return std::make_shared<ApplicationProxy>(options, saves); });
    }
};

class PerformanceSession final : public ipc::Service {
public:
    PerformanceSession() : Service("ISession") {
        on(0, "SetPerformanceConfiguration", [this](ipc::Request& request) {
            const auto mode = request.in<std::uint32_t>();
            configurations_[mode & 1U] = request.in<std::uint32_t>();
            return kSuccess;
        });
        on(1, "GetPerformanceConfiguration", [this](ipc::Request& request) {
            request.out(configurations_[request.in<std::uint32_t>() & 1U]);
            return kSuccess;
        });
        accept(2, "SetCpuOverclockEnabled");
    }

private:
    std::array<std::uint32_t, 2> configurations_ = {kNormalConfiguration, kBoostConfiguration};
};

class PerformanceManager final : public ipc::Service {
public:
    PerformanceManager() : Service("apm") {
        open(0, "OpenSession", [session = std::make_shared<PerformanceSession>()] { return session; });
        answer(1, "GetPerformanceMode", kBoostMode);
        answer(6, "IsCpuOverclockEnabled", std::uint8_t{0});
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_application_proxies(const SystemOptions& options, std::shared_ptr<SaveStore> saves) {
    return std::make_shared<ApplicationProxies>(options, saves);
}

std::shared_ptr<ipc::Service> create_performance_manager() {
    return std::make_shared<PerformanceManager>();
}

} // namespace switchport::services
