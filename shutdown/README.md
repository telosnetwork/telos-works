# Verify the Works shutdown MSIG

This directory contains the exact source and WASM for the Telos Zero mainnet [`tfsecuremsig/workssunset` proposal](https://msig.app/telos/tfsecuremsig/workssunset/). The proposal replaces the `works.decide` contract code. The shutdown blocks Works actions and TLOS transfers involving Works while leaving the existing contract ABI, account permissions, balances, and records in place. We verified that preservation after deploying this WASM on [testnet](https://test.telos.eosusa.io/v2/history/get_transaction?id=21a4b6ca56bd2316d847aca7c38b0d3f865b263ba391b6220d92698478a0bf43).

| What to verify | SHA-256 |
| --- | --- |
| [Shutdown WASM](works-freeze.wasm) | `dc9f42f38f40157cf7cd9a5b2d1c63981d9922d418da1c5a69454e0ff8a8ec3b` |
| Packed proposal transaction | `c02c9affba17466dd45db8b83d2e669f79db19e3a3e90874992bb782036a4837` |

The WASM hash covers the file deployed by the proposal's single `eosio::setcode` action. The proposal hash covers the entire packed transaction held by `eosio.msig`.

## Rebuild the WASM

Use [Antelope CDT 4.1.1 for Linux amd64](https://github.com/AntelopeIO/cdt/releases/tag/v4.1.1) and [Binaryen 132](https://github.com/WebAssembly/binaryen/releases/tag/version_132). From this directory, run the following with those versions on your PATH.

```sh
cdt-cpp -O2 -o works-freeze.cdt.wasm works-freeze.cpp
wasm-opt works-freeze.cdt.wasm --dce --remove-unused-module-elements -o works-freeze.rebuilt.wasm
sha256sum works-freeze.rebuilt.wasm works-freeze.wasm
```

Both hashes should match the WASM SHA-256 above. The Works maintenance contract in `contracts/works` is for independent deployments.
