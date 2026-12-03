/* ssguard.c: screen saver guard while a hardware video plays */
#pragma once
void ssguard_start(const char *socket_path, const char *appid);
void ssguard_state(int playing);
