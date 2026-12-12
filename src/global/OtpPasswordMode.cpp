#include "include/global/OtpPasswordMode.hpp"

#include "include/global/OtpPlaceholder.hpp"

namespace Configs {
    OtpPasswordSplit SplitOtpPassword(const QString &storedPassword, const QString &username) {
        const QString placeholder = QString::fromLatin1(kOtpPlaceholder);
        if (username.contains(placeholder)) return {OtpPasswordMode::Custom, storedPassword};
        const auto count = storedPassword.count(placeholder);
        if (count == 0) return {OtpPasswordMode::Prompt, storedPassword};
        if (count > 1) return {OtpPasswordMode::Custom, storedPassword};
        if (storedPassword == placeholder) return {OtpPasswordMode::CodeOnly, QString()};
        if (storedPassword.endsWith(placeholder)) return {OtpPasswordMode::PasswordThenCode, storedPassword.chopped(placeholder.size())};
        if (storedPassword.startsWith(placeholder)) return {OtpPasswordMode::CodeThenPassword, storedPassword.mid(placeholder.size())};
        return {OtpPasswordMode::Custom, storedPassword};
    }

    QString ComposeOtpPassword(OtpPasswordMode mode, const QString &password) {
        const QString placeholder = QString::fromLatin1(kOtpPlaceholder);
        switch (mode) {
            case OtpPasswordMode::PasswordThenCode: return password + placeholder;
            case OtpPasswordMode::CodeThenPassword: return placeholder + password;
            case OtpPasswordMode::CodeOnly: return placeholder;
            case OtpPasswordMode::Prompt:
            case OtpPasswordMode::Custom: return password;
        }
        return password;
    }

    OtpPasswordMode DefaultOtpPasswordMode(const QString &staticChallenge) {
        return staticChallenge.trimmed().isEmpty() ? OtpPasswordMode::PasswordThenCode : OtpPasswordMode::Prompt;
    }
} // namespace Configs
