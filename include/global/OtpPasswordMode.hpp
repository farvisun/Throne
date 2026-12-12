#pragma once

#include <QString>

namespace Configs {
    // Where a bound OTP code goes in a VPN login, as the profile editor offers it. The profile still stores one password
    // with an {otp} placeholder; these only read and write that form.
    enum class OtpPasswordMode {
        PasswordThenCode, // "secret{otp}"
        CodeThenPassword, // "{otp}secret"
        CodeOnly,         // "{otp}"
        Prompt,           // no placeholder: the server asks for the code on its own (static or dynamic challenge)
        Custom,           // anything else, edited raw
    };

    struct OtpPasswordSplit {
        OtpPasswordMode mode = OtpPasswordMode::Custom;
        // The password without the placeholder; for Custom, the stored text as is.
        QString password;
    };

    // How a stored username and password read; a placeholder in the username makes it Custom.
    OtpPasswordSplit SplitOtpPassword(const QString &storedPassword, const QString &username);

    // The stored password for a mode and the password typed beside it; Custom stores password unchanged.
    QString ComposeOtpPassword(OtpPasswordMode mode, const QString &password);

    // The mode for a profile that just got an OTP entry: Prompt when the server sets a static challenge, else
    // PasswordThenCode, the commonest server setup.
    OtpPasswordMode DefaultOtpPasswordMode(const QString &staticChallenge);
} // namespace Configs
