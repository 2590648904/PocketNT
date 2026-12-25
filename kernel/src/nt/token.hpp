// Access tokens. There are a few accounts, no passwords and little enforcement: a token says
// who a program runs as, because programs and services ask.
#pragma once
#include <initializer_list>
#include <memory>

#include "../object.hpp"

namespace pn {

enum class Account : u8 { User, System, LocalService, NetworkService };

struct Token : Object {
    Token() : Object(ObjType::Token) {}
    Account account = Account::User;
    bool impersonation = false;
    u8 level = 2;  // SECURITY_IMPERSONATION_LEVEL
    u64 enabled = 0;  // privileges, by their LUID
    u32 logon = 0;    // whose groups it has: a record of its logon, 0 for the account's usual ones
    u64 id = 0;
};

std::shared_ptr<Token> make_token(u64 state);
// The parts that travel to another process, as one number.
u64 token_state(Object* token);
u64 system_token_state();
u64 user_token_state();  // what the user's programs start with
std::shared_ptr<Token> process_token();  // the one this process runs with
void set_process_token(u64 state);
std::shared_ptr<Token> effective_token();  // the thread's, else the process's

u32 write_sid(u64 at, u8 authority, std::initializer_list<u32> subs);
u32 write_account_sid(u64 at, Account a);

}  // namespace pn
