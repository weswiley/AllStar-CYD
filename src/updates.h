#pragma once
namespace updates {
inline constexpr char current[]="0.23.0";
enum State { Idle, Checking, Available, Current, Installing, Failed, Restart };
State state();
const char *detail();
const char *version();
int progress();
int retry();
void start(bool install);
void confirmBoot();
}
