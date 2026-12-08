// SPDX-License-Identifier: Apache-2.0
// Translated messages (milestone 6.4 step 2): a small reader for the three ICU-style parts a
// translation needs, and no more.
//
//   {name}                                         the argument's value
//   {count, plural, =0 {none} one {# wolf} other {# wolves}}
//                                                  by the number (# is the number), by the
//                                                  language's plural rules, or an exact =N
//   {who, select, she {her} he {him} other {them}} by the argument's text; `other` is the rest
//   \{  \}  \#  \\                                 a brace, a hash or a backslash as itself
//
// An unknown {name} (no argument for it) is left as written, so a message is never made worse by
// an argument that wasn't given. A broken message (an unclosed brace, a plural with no `other`)
// is an error: check() says what is wrong, and format() returns the message as it was.
#pragma once

#include <map>
#include <string>

namespace midgard::messages {

using Args = std::map<std::string, std::string>;

// The plural category of a number in a language ("en", "pt-BR", "ru"): zero, one, two, few, many
// or other. A language this doesn't know has one and other, as English.
std::string plural_category(const std::string& language, double n);
// The languages whose plural rules are known (their base codes), for tests and the editor.
const char* const* plural_languages();

// "" if the message reads; else what is wrong with it.
std::string check(const std::string& message);
// The names a message uses ({count}, {who}): to compare a translation with its English.
std::map<std::string, int> placeholders(const std::string& message);

// Pseudo-localisation: the message as a stand-in for a longer, accented language, to see how a
// screen copes before anyone translates it. Letters get accents, the text is lengthened by about
// 40 % (with ~ marks) and wrapped in [ ], so what isn't translated stands out and what doesn't fit
// shows. {placeholders}, plural and select keys and escapes are kept: "Save {name}" becomes
// "[Šàvé {name} ~~~]", and the message still works.
std::string pseudo(const std::string& message);

// The message with its arguments in. If it can't be read, `error` (when given) says why and the
// message is returned unchanged.
std::string format(const std::string& message, const std::string& language, const Args& args,
                   std::string* error = nullptr);

}  // namespace midgard::messages
