#pragma once
#include <Kepler/turbomodule/KeplerTurboModule.h>

#include <memory>
#include <string>

namespace rp {

namespace tm = com::amazon::kepler::turbomodule;

// What the screens, written in TypeScript, can ask for. See src/index.ts.
class RemotePlay : public tm::KeplerTurboModule {
public:
    RemotePlay();
    ~RemotePlay() override;
    void aggregateMethods(tm::MethodAggregator<tm::KeplerTurboModule>& methods) const noexcept override;

    tm::JSObject load();
    void setLanguage(std::string name);
    bool saveAccount(std::string number);
    void saveMeter(bool on);
    void saveQuality(std::string name);
    void note(std::string text);  // into the system log
    void setListener(tm::Callback listener);
    tm::Promise searchConsoles();
    tm::Promise registerConsole(std::string address, std::string pin);
    void play(std::string window, bool hevc, double height, double fps, double bitrateKbps);
    void restAtTheEnd();
    tm::Promise stop();
    void setPad(double buttons, double l2, double r2, double leftX, double leftY, double rightX,
                double rightY);

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
};

}  // namespace rp
