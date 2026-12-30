#pragma once
#include <string>

#include "rp/registration.h"

namespace rp {

// Sony's own page to sign in on. The password is given there and never here.
extern const char kSignInPage[];
// Whose account it is, from the address of the page after signing in. Throws
// std::runtime_error, with a message for the person playing.
AccountId accountFrom(const std::string& address);

}  // namespace rp
