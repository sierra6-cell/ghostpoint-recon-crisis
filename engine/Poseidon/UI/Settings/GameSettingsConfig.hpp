#pragma once

#include <string>
#include <optional>

namespace Poseidon
{
class GameSettingsConfig
{
  public:
    struct Environment
    {
        virtual ~Environment() = default;
        virtual std::string DetectSystemLanguage() const = 0;
    };

    std::string textLanguage;
    std::string voiceLanguage;
    std::string activeProfile;
    bool blood = true;
    float preferredViewDistance = 900.0f;
    bool respectMissionViewDistance = true;
    float objectDistance = kDefaultObjectDistance; // objects drawn this share of the view distance
    float fieldOfView = 1.0f;                      // the normal view's width, against the stock one

    static constexpr float kMinObjectDistance = 0.3f, kMaxObjectDistance = 1.0f;
    static constexpr float kDefaultObjectDistance = 2.0f / 3.0f;
    static constexpr float kMinFieldOfView = 0.8f, kMaxFieldOfView = 1.4f;

    static constexpr float kMinViewDistance = 100.0f;
    static constexpr float kMaxViewDistance = 5000.0f;

    void LoadDefaults();
    void LoadDefaults(const Environment& env);
    bool Normalize();
    bool Normalize(const Environment& env);
    bool Load(const std::string& path);
    bool Save(const std::string& path) const;
};

bool EnsureGameSettingsFile(GameSettingsConfig& cfg, const std::string& path,
                            const GameSettingsConfig::Environment& env, bool* created = nullptr);
void LoadGameSettings();
void SaveGameSettings();
std::string LoadActiveProfile();
void SaveActiveProfile(const std::string& name);

const std::string& GetSelectedVoiceLanguage();
void SetSelectedVoiceLanguage(const std::string& language);
float GetSelectedPreferredViewDistance();
void SetSelectedPreferredViewDistance(float distance);
bool GetRespectMissionViewDistance();
void SetRespectMissionViewDistance(bool enabled);
float ClampPreferredViewDistance(float distance);
float GetObjectDistance();
void SetObjectDistance(float share);
float ClampObjectDistance(float share);
float GetFieldOfView();
void SetFieldOfView(float scale);
float ClampFieldOfView(float scale);
// The view this wide (tan of half its width) with the setting: the normal view as
// the setting has it, one zoomed in or through a sight as it is, between them partly
float ViewWithSetting(float fov, float scale);
float ResolveEffectiveViewDistance(float preferredViewDistance, bool respectMissionViewDistance,
                                   const std::optional<float>& missionViewDistance);

} // namespace Poseidon
