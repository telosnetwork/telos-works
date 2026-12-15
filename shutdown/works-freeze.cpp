#include <eosio/name.hpp>

extern "C" {
[[eosio::wasm_import]] void eosio_assert(uint32_t condition, const char* message);
[[eosio::wasm_import]] uint32_t read_action_data(void* destination, uint32_t size);
}

extern "C" [[eosio::wasm_entry]] void apply(uint64_t receiver, uint64_t code, uint64_t action) {
   if (receiver == code) {
      eosio_assert(0, "Telos Works is closed");
   }

   constexpr eosio::name token{"eosio.token"};
   constexpr eosio::name transfer{"transfer"};
   if (code == token.value && action == transfer.value) {
      uint64_t parties[2];
      eosio_assert(read_action_data(parties, sizeof(parties)) == sizeof(parties),
                   "Invalid token transfer notification");
      eosio_assert(parties[0] != receiver && parties[1] != receiver,
                   "Telos Works transfers are paused");
   }
}
