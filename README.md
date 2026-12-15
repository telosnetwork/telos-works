# Telos Works
Telos Works is a Worker Proposal System for the Telos Blockchain Network.

> **Telos Works is being sunset.** A [shutdown multisig](https://msig.app/telos/tfsecuremsig/workssunset/) is pending on Telos Zero mainnet. Please stop making deposits and creating new proposals through the service. The shutdown is designed to keep historical proposals and recorded balances readable on-chain.
>
> This repository retains the patched source for reference and independent deployments. The setup and deployment commands below are for your own contract instance.
>
> [Verify the exact mainnet shutdown source and WASM](shutdown/).


## Setup

To begin, navigate to the project directory: `telos-works/`

    mkdir build && mkdir build/example

    chmod +x build.sh

    chmod +x deploy.sh

## Build

    ./build.sh works

## Test

    cd build/tests

    ./unit_test -l all -r detailed -t works_tests -- --verbose

## Deploy

    ./deploy.sh works { account } { mainnet | testnet | local }
