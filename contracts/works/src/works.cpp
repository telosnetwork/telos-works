#include "../include/works.hpp"

using namespace decidespace;

//======================== admin actions ========================

ACTION works::init(string app_name, string app_version, name initial_admin) {

    //authenticate
    require_auth(get_self());
    
    //open config singleton
    config_singleton configs(get_self(), get_self().value);

    //validate
    check(!configs.exists(), "contract already initialized");
    check(is_account(initial_admin), "initial admin account doesn't exist");

    //initialize
    config initial_conf = {
        app_name, //app_name
        app_version, //app_version
        initial_admin, //admin
        asset(0, TLOS_SYM), //available_funds
        asset(0, TLOS_SYM), //reserved_funds
        asset(0, TLOS_SYM), //deposited_funds
        asset(0, TLOS_SYM), //paid_funds
        double(5.0), //quorum_threshold
        double(50.0), //yes_threshold
        double(3.0), //quorum_refund_threshold
        double(35.0), //yes_refund_threshold
        asset(300000, TLOS_SYM), //min_fee
        double(5.0), //fee_percent
        uint16_t(1), //min_milestones
        uint16_t(12), //max_milestones
        uint32_t(1'000'000), //milestone_length
        asset(10000000, TLOS_SYM), //min_requested
        asset(5000000000, TLOS_SYM) //max_requested
    };

    //set initial config
    configs.set(initial_conf, get_self());

}

ACTION works::setversion(string new_version) {

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //authenticate
    require_auth(conf.admin);

    //change version
    conf.app_version = new_version;

    //set new config
    configs.set(conf, get_self());

}

ACTION works::setadmin(name new_admin) {

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //authenticate
    require_auth(conf.admin);

    //change version
    conf.admin = new_admin;

    //set new config
    configs.set(conf, get_self());

}

ACTION works::setthresh(double new_quorum_thresh, double new_yes_thresh, double new_quorum_refund_thresh, double new_yes_refund_thresh) {

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //authenticate
    require_auth(conf.admin);

    uint32_t q, y, rq, ry;
    check(works_security::percentage_units(new_quorum_thresh, q) &&
          works_security::percentage_units(new_yes_thresh, y) &&
          works_security::percentage_units(new_quorum_refund_thresh, rq) &&
          works_security::percentage_units(new_yes_refund_thresh, ry),
          "thresholds must be finite percentages in [0,100] with at most two decimals");
    thresholds_singleton limits(get_self(), get_self().value);
    limits.set(thresholds{q, y, rq, ry}, get_self());

    //Keep legacy fields readable; all decisions use integer basis points.
    conf.quorum_threshold = new_quorum_thresh;
    conf.yes_threshold = new_yes_thresh;
    conf.quorum_refund_threshold = new_quorum_refund_thresh;
    conf.yes_refund_threshold = new_yes_refund_thresh;

    //set new config
    configs.set(conf, get_self());

}

ACTION works::setballotcap(uint32_t max_retained) {
    config_singleton configs(get_self(), get_self().value);
    require_auth(configs.get().admin);
    check(max_retained <= 1024, "retained ballot cap exceeds hard maximum");
    ballot_budget_singleton budgets(get_self(), get_self().value);
    auto budget = budgets.get_or_default();
    check(max_retained == 0 || max_retained >= budget.retained, "clean retained ballots before reducing cap");
    budget.max_retained = max_retained;
    budgets.set(budget, get_self());
}

ACTION works::setmlength(uint32_t new_milestone_length) {

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //authenticate
    require_auth(conf.admin);

    decide::config_singleton decide_configs(DECIDE_N, DECIDE_N.value);
    auto dc = decide_configs.get();
    check(new_milestone_length >= dc.times.at("minballength"_n), "milestone length below Decide minimum");
    check(new_milestone_length <= 365 * 86400, "milestone length exceeds one year");
    //change milestone length
    conf.milestone_length = new_milestone_length;

    //set new config
    configs.set(conf, get_self());

}

//======================== proposal actions ========================

ACTION works::draftprop(string title, string description, string content, name proposal_name, name proposer, name category, asset total_requested, optional<uint16_t> milestones) {

    //authenticate
    require_auth(proposer);

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    uint16_t milestone_count = 1;

    if (milestones) {
        milestone_count = *milestones;
    }



    //validate
    check(total_requested <= conf.max_requested, "requested amount exceeds allowed maximum");
    check(total_requested >= conf.min_requested, "requested amount is less than minimum");
    check(total_requested.amount > 0, "requested amount must be a positive number");
    check(total_requested.symbol == TLOS_SYM, "requested amount must be in TLOS");
    check(milestone_count > 0, "milestones must be greater than 0");
    check(milestone_count <= conf.max_milestones, "too many milestones");
    check(valid_category(category), "invalid works category");
    validate_text(title, description, content);
    check(proposal_name.value != 0, "proposal name cannot be empty");
    check(total_requested.amount >= milestone_count, "each milestone must request at least one raw unit");
    asset per_milestone(total_requested.amount / milestone_count, TLOS_SYM);

    //open proposals table
    proposals_table proposals(get_self(), get_self().value);

    //emplace new proposal
    proposals.emplace(proposer, [&](auto& col) {
        col.title = title;
        col.description = description;
        col.content = content;
        col.proposal_name = proposal_name;
        col.proposer = proposer;
        col.category = category;
        col.status = name("drafting");
        col.current_ballot = name(0);
        col.fee = asset(0, TLOS_SYM);
        col.refunded = false;
        col.total_requested = total_requested;
        col.remaining = asset(0, TLOS_SYM);
        col.milestones = milestone_count;
        col.current_milestone = uint16_t(1);
    });

    //initialize
    map<name, asset> blank_results;
    blank_results["yes"_n] = asset(0, VOTE_SYM);
    blank_results["no"_n] = asset(0, VOTE_SYM);
    blank_results["abstain"_n] = asset(0, VOTE_SYM);

    //emplace each milestone
    for (uint16_t i = 1; i <= milestone_count; i++) {

        //open milestones table
        milestones_table milestones(get_self(), proposal_name.value);

        //initialize
        name ms_ballot_name = name(0);

        if (i == 1) {
            ms_ballot_name = proposal_name;
        }

        //emplace milestone
        milestones.emplace(proposer, [&](auto& col) {
            col.milestone_id = uint64_t(i);
            col.status = name("queued");
            col.requested = per_milestone;
            if (i == milestone_count) col.requested.amount += total_requested.amount % milestone_count;
            col.report = "";
            col.ballot_name = ms_ballot_name;
            col.ballot_results = blank_results;
        });

    }

}

ACTION works::launchprop(name proposal_name) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //authenticate
    require_auth(prop.proposer);

    //open milestones table, get milestone
    milestones_table milestones(get_self(), proposal_name.value);
    auto& ms = milestones.get(uint64_t(1), "milestone not found");

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //initialize
    asset proposal_fee = asset(int64_t(prop.total_requested.amount * conf.fee_percent / 100), TLOS_SYM);
    asset newballot_fee = ballot_topup();
    time_point_sec now = time_point_sec(current_time_point());
    time_point_sec ballot_end_time = now + conf.milestone_length;
    vector<name> ballot_options = { name("yes"), name("no"), name("abstain") };

    if (proposal_fee < conf.min_fee) {
        proposal_fee = conf.min_fee;
    }

    validate_text(prop.title, prop.description, prop.content);
    validate_ballot_name(proposal_name);
    reserve_ballot_slot(proposal_name, prop.proposer);
    check(prop.total_requested >= conf.min_requested, "requested amount is less than minimum");
    //charge proposal fee and newballot_fee
    sub_balance(prop.proposer, proposal_fee + newballot_fee);

    //validate
    check(prop.status == "drafting"_n, "proposal must be in drafting mode to launch");
    check(prop.total_requested <= conf.max_requested, "total requested is more than maximum allowed");
    check(prop.milestones <= conf.max_milestones, "milestones is more than maximum allowed");
    check(prop.current_milestone == 1, "proposal must be in its first milestone to launch");
    check(ms.status == "queued"_n, "milestone must be queued to start");
    check(conf.deposited_funds >= proposal_fee + newballot_fee, "not enough deposited funds");

    //update proposal
    proposals.modify(prop, same_payer, [&](auto& col) {
        col.status = name("inprogress");
        col.fee = proposal_fee;
        col.current_ballot = proposal_name;
    });

    //update milestone
    milestones.modify(ms, same_payer, [&](auto& col) {
        col.status = name("voting");
    });

    //update and set config
    conf.deposited_funds -= (proposal_fee + newballot_fee);
    configs.set(conf, get_self());

    //send transfer inline to pay for newballot fee
    if (newballot_fee.amount > 0) {
        action(permission_level{get_self(), name("active")}, name("eosio.token"), name("transfer"), make_tuple(
            get_self(), DECIDE_N, newballot_fee, string("Telos Works Ballot Fee Payment")
        )).send();
    }

    //send inline newballot
    decide::newballot_action newballot_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    newballot_act.send(proposal_name, name("proposal"), get_self(), VOTE_SYM, name("1token1vote"), ballot_options);
    
    //send inline editdetails
    decide::editdetails_action editdetails_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    editdetails_act.send(proposal_name, prop.title, prop.description, prop.content);

    //toggle ballot votestake on (default is off)
    decide::togglebal_action togglebal_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    treasuries_table vote_treasuries(DECIDE_N, DECIDE_N.value);
    if (!vote_treasuries.get(VOTE_SYM.code().raw()).settings.at("stakeable"_n))
        togglebal_act.send(proposal_name, name("votestake"));
    
    //send inline openvoting
    decide::openvoting_action openvoting_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    openvoting_act.send(proposal_name, ballot_end_time);

}

ACTION works::cancelprop(name proposal_name, string memo) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //authenticate
    require_auth(prop.proposer);

    //validate
    check(prop.status == "inprogress"_n, "proposal must be in progress to cancel");
    
    //fail each remaining milestone
    for (auto i = prop.current_milestone; i <= prop.milestones; i++) {

        //open milestones table
        milestones_table milestones(get_self(), proposal_name.value);
        auto& ms = milestones.get(i, "milestone not found");

        //update milestone
        milestones.modify(ms, same_payer, [&](auto& col) {
            col.status = "failed"_n;
        });

    }

    //Closed failed milestones need no Decide cancellation.
    decide::ballots_table ballots(DECIDE_N, DECIDE_N.value);
    const auto& bal = ballots.get(prop.current_ballot.value, "ballot not found");
    check(bal.publisher == get_self(), "unexpected ballot publisher");
    if (bal.status == "voting"_n) {
        decide::cancelballot_action cancelballot_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
        cancelballot_act.send(prop.current_ballot, string("Telos Works Cancel Ballot"));
    } else {
        check(bal.status == "closed"_n, "ballot must be voting or closed");
    }

    //modify proposal
    proposals.modify(prop, same_payer, [&](auto& col) {
        col.status = name("cancelled");
    });
    release_remaining(proposal_name);

}

ACTION works::deleteprop(name proposal_name) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //validate
    check(prop.status == "drafting"_n || prop.status == "failed"_n || prop.status == "cancelled"_n || prop.status == "completed"_n, 
        "proposal must be drafting, failed, cancelled, or completed to delete");

    //authenticate
    if (prop.status == "drafting"_n) {
        require_auth(prop.proposer);
    }

    //Idempotent release also validates legacy reservation amounts.
    release_remaining(proposal_name);

    //delete each milestone
    for (auto i = 1; i <= prop.milestones; i++) {

        //open milestones table, get milestone
        milestones_table milestones(get_self(), proposal_name.value);
        auto& ms = milestones.get(i, "milestone not found");

        //erase milestone
        milestones.erase(ms);

    }

    //delete proposal
    proposals.erase(prop);

}

//======================== milestone actions ========================

ACTION works::addmilestone(name proposal_name, asset requested) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //authenticate
    require_auth(prop.proposer);

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //open milestones table
    milestones_table milestones(get_self(), proposal_name.value);

    //validate
    check(prop.status == "drafting"_n, "proposal must be in drafting mode to add milestone");
    check(requested.amount > 0, "must request a positive amount");
    check(prop.total_requested + requested <= conf.max_requested, "requested funds too high");
    check(prop.total_requested + requested >= conf.min_requested, "requested amount is less than minimum");
    check(prop.milestones + 1 <= conf.max_milestones, "proposal has reached the max allowed milestones");

    //initialize
    uint64_t new_ms_id = prop.milestones + 1;
    map<name, asset> blank_results;
    blank_results["yes"_n] = asset(0, VOTE_SYM);
    blank_results["no"_n] = asset(0, VOTE_SYM);
    blank_results["abstain"_n] = asset(0, VOTE_SYM);

    //add new milestone
    milestones.emplace(prop.proposer, [&](auto& col) {
        col.milestone_id = new_ms_id;
        col.status = name("queued");
        col.requested = requested;
        col.report = "";
        col.ballot_name = name(0);
        col.ballot_results = blank_results;
    });

    //update proposal
    proposals.modify(prop, same_payer, [&](auto& col) {
        col.total_requested += requested;
        col.milestones += 1;
    });

}

ACTION works::rmvmilestone(name proposal_name) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //authenticate
    require_auth(prop.proposer);

    //open milestones table, get last milestone
    milestones_table milestones(get_self(), proposal_name.value);
    auto& ms = milestones.get(uint64_t(prop.milestones), "milestone not found");

    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();
    check(prop.total_requested - ms.requested >= conf.min_requested, "requested amount is less than minimum");
    //validate
    check(prop.status == "drafting"_n, "proposal must be in drafting mode to remove milestone");
    check(prop.milestones > 1, "proposal must have at least one milestone");
    check(prop.total_requested - ms.requested > asset(0, TLOS_SYM), "total requested amount cannot be below zero");

    //update proposal
    proposals.modify(prop, same_payer, [&](auto& col) {
        col.total_requested -= ms.requested;
        col.milestones -= 1;
    });

    //erase milestone
    milestones.erase(ms);

}

ACTION works::editms(name proposal_name, uint64_t milestone_id, asset new_requested) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //authenticate
    require_auth(prop.proposer);

    //open milestones table, get milestone
    milestones_table milestones(get_self(), proposal_name.value);
    auto& ms = milestones.get(milestone_id, "milestone not found");

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //initialize
    asset request_delta = new_requested - ms.requested;
    asset new_total_requested = prop.total_requested + request_delta;

    //validate
    check(prop.status == "drafting"_n, "proposal must be in drafting mode to edit milestones");
    check(ms.status == "queued"_n, "milestone must be queued to edit");
    check(new_requested.amount > 0, "must request a postitive amount");
    check(new_total_requested >= conf.min_requested && new_total_requested <= conf.max_requested, "invalid total requested amount");

    //update milestone
    milestones.modify(ms, same_payer, [&](auto& col) {
        col.requested = new_requested;
    });

    //update proposal
    proposals.modify(prop, same_payer, [&](auto& col) {
        col.total_requested = new_total_requested;
    });

}

ACTION works::closems(name proposal_name) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //Anyone may finalize an expired ballot; no payout authority is granted.

    //open milestones table, get milestone
    milestones_table milestones(get_self(), proposal_name.value);
    auto& ms = milestones.get(prop.current_milestone, "milestone not found");

    //validate
    check(prop.status == "inprogress"_n, "proposal must be in progress to close milestone");
    check(ms.status == "voting"_n, "milestone must be voting to close");
    check(prop.current_ballot == ms.ballot_name, "current ballot and milestone ballot mismatch");
    
    decide::ballots_table ballots(DECIDE_N, DECIDE_N.value);
    const auto& bal = ballots.get(ms.ballot_name.value, "ballot not found");
    check(bal.publisher == get_self(), "unexpected ballot publisher");
    check(time_point_sec(current_time_point()) > bal.end_time, "ballot has not expired");
    //send inline closeballot
    decide::closevoting_action closevoting_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    closevoting_act.send(ms.ballot_name, true);

}

ACTION works::submitreport(name proposal_name, string report) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //authenticate
    require_auth(prop.proposer);

    //open milestones table, get milestone
    milestones_table milestones(get_self(), proposal_name.value);
    auto& ms = milestones.get(prop.current_milestone, "milestone not found");

    //validate
    check(prop.status == "inprogress"_n, "must submit report when proposal is in progress");
    check(ms.status == "voting"_n || ms.status == "passed"_n || ms.status == "failed"_n, "milestone must be voting, passed, or failed to submit report");
    check(report != "" && report.size() <= 4096, "report must contain 1 to 4096 bytes");

    //TODO: further report validation

    //update milestone
    milestones.modify(ms, same_payer, [&](auto& col) {
        col.report = report;
    });

}

ACTION works::claimfunds(name proposal_name) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //authenticate
    require_auth(prop.proposer);

    //open milestones table, get milestone
    milestones_table milestones(get_self(), proposal_name.value);
    auto& ms = milestones.get(prop.current_milestone, "milestone not found");

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //validate
    check(prop.status == "inprogress"_n, "proposal must be in progress to claim funds");
    check(ms.status == "passed"_n, "milestone must be passed to claim funds");
    check(ms.report != "", "must submit report to claim funds");
    check(prop.remaining >= ms.requested && conf.reserved_funds >= ms.requested, "insufficient reserved funds");

    //TODO: further report validation

    //update milestone
    milestones.modify(ms, same_payer, [&](auto& col) {
        col.status = name("paid");
    });

    //initialize
    name new_prop_status = prop.status;
    asset new_remaining = prop.remaining - ms.requested;

    //if final milestone
    if (prop.current_milestone == prop.milestones) {

        //update proposal status to completed
        new_prop_status = "completed"_n;

    }

    //update proposal
    proposals.modify(prop, same_payer, [&](auto& col) {
        col.status = new_prop_status;
        col.remaining = new_remaining;
    });

    //update and set conf
    conf.reserved_funds -= ms.requested;
    conf.paid_funds += ms.requested;
    conf.deposited_funds += ms.requested;
    configs.set(conf, get_self());

    //move requresed funds to proposer account
    add_balance(prop.proposer, ms.requested);
    if (new_prop_status == "completed"_n) release_remaining(proposal_name);

}

ACTION works::nextms(name proposal_name, name ballot_name) {

    //open proposals table, get proposal
    proposals_table proposals(get_self(), get_self().value);
    auto& prop = proposals.get(proposal_name.value, "proposal not found");

    //authenticate
    require_auth(prop.proposer);

    //initialize
    uint64_t next_milestone = prop.current_milestone + 1;
    name last_ms_status = get_milestone_status(proposal_name, prop.current_milestone);

    //open milestones table, get milestone
    milestones_table milestones(get_self(), proposal_name.value);
    auto& next_ms = milestones.get(next_milestone, "milestone not found");

    //open config singleton, get config
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();

    //validate
    check(prop.status == "inprogress"_n, "proposal must be in progress to advance");
    validate_text(prop.title, prop.description, prop.content);
    validate_ballot_name(ballot_name);
    reserve_ballot_slot(ballot_name, prop.proposer);
    check(prop.current_milestone < prop.milestones, "no milestones left");
    check(next_ms.status == "queued"_n, "next milestone must be queued to advance");
    check(last_ms_status == name("failed") || last_ms_status == name("paid"), "last milestone must be failed or paid to advance");

    //update proposal
    proposals.modify(prop, same_payer, [&](auto& col) {
        col.current_ballot = ballot_name;
        col.current_milestone += 1;
    });

    //update new milestone
    milestones.modify(next_ms, same_payer, [&](auto& col) {
        col.status = "voting"_n;
        col.ballot_name = ballot_name;
    });

    //initialize
    vector<name> ballot_options = { name("yes"), name("no"), name("abstain") };
    time_point_sec ballot_end_time = time_point_sec(current_time_point()) + conf.milestone_length;
    asset newballot_fee = ballot_topup();

    //charge telos decide newballot fee
    sub_balance(prop.proposer, newballot_fee);
    check(conf.deposited_funds >= newballot_fee, "not enough deposited funds");
    conf.deposited_funds -= newballot_fee;
    configs.set(conf, get_self());

    //send transfer inline to pay for newballot fee
    if (newballot_fee.amount > 0) {
        action(permission_level{get_self(), name("active")}, name("eosio.token"), name("transfer"), make_tuple(
            get_self(), DECIDE_N, newballot_fee, string("Telos Works Ballot Fee Payment")
        )).send();
    }

    //send inline newballot
    decide::newballot_action newballot_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    newballot_act.send(ballot_name, name("proposal"), get_self(), VOTE_SYM, name("1token1vote"), ballot_options);

    //send inline editdetails
    decide::editdetails_action editdetails_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    editdetails_act.send(ballot_name, prop.title, prop.description, prop.content);

    //send inline togglebal
    decide::togglebal_action togglebal_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    treasuries_table vote_treasuries(DECIDE_N, DECIDE_N.value);
    if (!vote_treasuries.get(VOTE_SYM.code().raw()).settings.at("stakeable"_n))
        togglebal_act.send(ballot_name, name("votestake"));

    //send inline openvoting
    decide::openvoting_action openvoting_act(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    openvoting_act.send(ballot_name, ballot_end_time);

}

//======================== account actions ========================

ACTION works::withdraw(name account_name, asset quantity) {

    //authenticate
    require_auth(account_name);

    //validate
    check(quantity.symbol == TLOS_SYM, "must withdraw TLOS");
    check(quantity.amount > 0, "must withdraw positive amount");

    //subtract balance from account
    sub_balance(account_name, quantity);
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();
    check(conf.deposited_funds >= quantity, "insufficient deposited funds");
    conf.deposited_funds -= quantity;
    configs.set(conf, get_self());

    //inline transfer
    action(permission_level{get_self(), name("active")}, name("eosio.token"), name("transfer"), make_tuple(
        get_self(), //from
        account_name, //to
        quantity, //quantity
        std::string("Telos Works Withdrawal") //memo
    )).send();

}

ACTION works::deleteacct(name account_name) {

    //authenticate
    require_auth(account_name);
    
    //open accounts table, get account
    accounts_table accounts(get_self(), account_name.value);
    auto& acct = accounts.get(TLOS_SYM.code().raw(), "account not found");

    //validate
    check(acct.balance.amount == 0, "account must be empty to delete");

    //delete account
    accounts.erase(acct);

}

//======================== notification functions ========================

void works::catch_transfer(name from, name to, asset quantity, string memo) {

    //get initial receiver contract
    name rec = get_first_receiver();

    //validate
    if (rec == name("eosio.token") && to == get_self() && from != get_self() && quantity.symbol == TLOS_SYM) {
        
        check(quantity.is_valid() && quantity.amount > 0, "invalid deposit");
        //parse memo
        //skips emplacement if memo is skip
        if (memo == std::string("skip")) { 
            return;
        }

        //open config singleton, get config
        config_singleton configs(get_self(), get_self().value);
        auto conf = configs.get();

        //adds to available funds
        if (memo == std::string("fund") || memo == std::string("Transfer worker proposal share to works.decide account")) { 
            
            //update available funds
            conf.available_funds += quantity;

            //set new config
            configs.set(conf, get_self());

        } else {

            //open accounts table, search for account
            accounts_table accounts(get_self(), from.value);
            auto acct = accounts.find(TLOS_SYM.code().raw());

            //emplace account if not found, update if exists
            if (acct == accounts.end()) {
                //make new account
                accounts.emplace(get_self(), [&](auto& col) {
                    col.balance = quantity;
                });
            } else {
                //update existing account
                accounts.modify(*acct, same_payer, [&](auto& col) {
                    col.balance += quantity;
                });

            }
            conf.deposited_funds += quantity;

            configs.set(conf, get_self());
        }

    } else if (rec == "eosio.token"_n && from == get_self() && quantity.symbol == TLOS_SYM) {
        
        //open configs singleton, get config
        config_singleton configs(get_self(), get_self().value);
        auto conf = configs.get();

        accounts_table custody("eosio.token"_n, get_self().value);
        const auto& liquid = custody.get(TLOS_SYM.code().raw(), "TLOS custody balance not found");
        check(liquid.balance >= conf.deposited_funds + conf.available_funds + conf.reserved_funds,
              "Works custody would fall below recorded liabilities");

    }

}

void works::catch_broadcast(name ballot_name, map<name, asset> final_results, uint32_t total_voters) {
    if (get_first_receiver() != DECIDE_N) return;
    require_auth(DECIDE_N);
    //A genuine notification can be forwarded. Bind it to Decide's stored ballot.
    decide::ballots_table ballots(DECIDE_N, DECIDE_N.value);
    auto bal = ballots.find(ballot_name.value);
    if (bal == ballots.end() || bal->publisher != get_self()) return;
    check(bal->status == "closed"_n && time_point_sec(current_time_point()) > bal->end_time,
          "ballot must be closed and expired");
    check(bal->treasury_symbol == VOTE_SYM && bal->voting_method == "1token1vote"_n &&
          !bal->settings.at("lightballot"_n), "invalid Works ballot policy");
    check(final_results == bal->options && total_voters == bal->total_voters, "broadcast differs from stored results");
    check(final_results.size() == 3 && final_results.count("yes"_n) && final_results.count("no"_n) &&
          final_results.count("abstain"_n), "unexpected ballot options");
    for (const auto& result : final_results)
        check(result.second.is_valid() && result.second.symbol == VOTE_SYM && result.second.amount >= 0,
              "invalid vote amount");

    proposals_table proposals(get_self(), get_self().value);
    auto byballot = proposals.get_index<"byballot"_n>();
    auto it = byballot.lower_bound(ballot_name.value);
    name matched;
    for (; it != byballot.end() && it->current_ballot == ballot_name; ++it) {
        if (it->status != "inprogress"_n) continue;
        milestones_table milestones(get_self(), it->proposal_name.value);
        const auto& ms = milestones.get(it->current_milestone, "milestone not found");
        if (ms.status != "voting"_n || ms.ballot_name != ballot_name) continue;
        check(matched.value == 0, "ambiguous active ballot mapping");
        matched = it->proposal_name;
    }
    //Unknown, already settled, and colliding draft rows cannot consume a result.
    if (matched.value == 0) return;
    const auto& prop = proposals.get(matched.value);
    milestones_table milestones(get_self(), matched.value);
    const auto& ms = milestones.get(prop.current_milestone);
    treasuries_table treasuries(DECIDE_N, DECIDE_N.value);
    const auto& trs = treasuries.get(VOTE_SYM.code().raw(), "treasury not found");
    check(trs.supply.is_valid() && trs.supply.symbol == VOTE_SYM && trs.supply.amount > 0, "invalid VOTE supply");
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();
    thresholds_singleton limits(get_self(), get_self().value);
    thresholds t;
    if (limits.exists()) t = limits.get();
    else {
        check(works_security::percentage_units(conf.quorum_threshold, t.quorum) &&
              works_security::percentage_units(conf.yes_threshold, t.yes) &&
              works_security::percentage_units(conf.quorum_refund_threshold, t.refund_quorum) &&
              works_security::percentage_units(conf.yes_refund_threshold, t.refund_yes),
              "legacy thresholds must be normalized by admin");
    }
    const auto yes = final_results.at("yes"_n);
    const auto non_abstain = yes + final_results.at("no"_n);
    const auto total = non_abstain + final_results.at("abstain"_n);
    const bool approve = yes.amount > 0 && works_security::meets(total.amount, trs.supply.amount, t.quorum) &&
                         works_security::meets(yes.amount, non_abstain.amount, t.yes);
    const bool refund = approve || (yes.amount > 0 && works_security::meets(total.amount, trs.supply.amount, t.refund_quorum) &&
                                    works_security::meets(yes.amount, non_abstain.amount, t.refund_yes));
    name status = "inprogress"_n;
    asset remaining = prop.remaining;
    if (prop.current_milestone == 1) {
        if (approve) {
            check(conf.available_funds >= prop.total_requested, "insufficient available funds");
            conf.available_funds -= prop.total_requested;
            conf.reserved_funds += prop.total_requested;
            remaining = prop.total_requested;
        } else status = "failed"_n;
        if (refund && !prop.refunded) {
            add_balance(prop.proposer, prop.fee);
            conf.deposited_funds += prop.fee;
        }
    } else if (!approve && (prop.current_milestone == prop.milestones ||
               get_milestone_status(matched, prop.current_milestone - 1) == "failed"_n)) {
        status = "failed"_n;
    }
    configs.set(conf, get_self());
    proposals.modify(prop, same_payer, [&](auto& col) {
        col.status = status;
        col.refunded = prop.refunded || (prop.current_milestone == 1 && refund);
        col.remaining = remaining;
    });
    milestones.modify(ms, same_payer, [&](auto& col) {
        col.status = approve ? "passed"_n : "failed"_n;
        col.ballot_results = final_results;
    });
    if (status == "failed"_n) release_remaining(matched);
}

//======================== functions ========================

void works::sub_balance(name account_owner, asset quantity) {

    //open accounts table, get account
    accounts_table accounts(get_self(), account_owner.value);
    auto& acct = accounts.get(TLOS_SYM.code().raw(), "sub_balance: account not found");

    //validate
    check(quantity.is_valid() && quantity.symbol == TLOS_SYM && quantity.amount >= 0, "invalid balance debit");
    check(acct.balance >= quantity, "sub_balance: insufficient funds >>> needed: " + asset(quantity.amount - acct.balance.amount, TLOS_SYM).to_string());

    //subtract quantity from balance
    accounts.modify(acct, same_payer, [&](auto& col) {
        col.balance -= quantity;
    });


}

void works::add_balance(name account_owner, asset quantity) {
    check(quantity.is_valid() && quantity.symbol == TLOS_SYM && quantity.amount >= 0, "invalid balance credit");
    accounts_table accounts(get_self(), account_owner.value);
    auto acct = accounts.find(TLOS_SYM.code().raw());
    if (acct == accounts.end()) accounts.emplace(get_self(), [&](auto& col) { col.balance = quantity; });
    else accounts.modify(*acct, same_payer, [&](auto& col) { col.balance += quantity; });
}

bool works::valid_category(name category) {

    //check category name
    switch (category.value) {
        case (name("marketing").value):
            return true;
        case (name("apps").value):
            return true;
        case (name("developers").value):
            return true;
        case (name("education").value):
            return true;
        default:
            return false;
    }

}

name works::get_milestone_status(name proposal_name, uint64_t milestone_id) {

    //open milestones table, get milestone
    milestones_table milestones(get_self(), proposal_name.value);
    auto& ms = milestones.get(milestone_id, "get_milestone_status: milestone not found");

    return ms.status;

}

void works::validate_text(const string& title, const string& description, const string& content) {
    check(title.size() <= 128 && description.size() <= 512 && content.size() <= 2048,
          "proposal text exceeds byte limits (128/512/2048)");
}

void works::validate_ballot_name(name ballot_name) {
    check(ballot_name.value != 0, "ballot name cannot be empty");
    decide::ballots_table ballots(DECIDE_N, DECIDE_N.value);
    check(ballots.find(ballot_name.value) == ballots.end(), "ballot name already exists");
    //Do not reuse a current ballot name even if its Decide row was deleted.
    proposals_table proposals(get_self(), get_self().value);
    auto index = proposals.get_index<"byballot"_n>();
    auto it = index.lower_bound(ballot_name.value);
    for (; it != index.end() && it->current_ballot == ballot_name; ++it)
        check(it->status != "inprogress"_n, "ballot name is already active");
}

asset works::ballot_topup() {
    decide::config_singleton configs(DECIDE_N, DECIDE_N.value);
    const auto conf = configs.get();
    const auto fee = conf.fees.at("ballot"_n);
    check(fee.is_valid() && fee.symbol == TLOS_SYM && fee.amount >= 0, "invalid Decide ballot fee");
    decide::accounts_table accounts(DECIDE_N, get_self().value);
    auto it = accounts.find(TLOS_SYM.code().raw());
    asset credit(0, TLOS_SYM);
    if (it != accounts.end()) credit = it->balance;
    check(credit.is_valid() && credit.symbol == TLOS_SYM && credit.amount >= 0, "invalid Decide credit");
    return fee > credit ? fee - credit : asset(0, TLOS_SYM);
}

void works::release_remaining(name proposal_name) {
    proposals_table proposals(get_self(), get_self().value);
    const auto& prop = proposals.get(proposal_name.value);
    check(prop.remaining.symbol == TLOS_SYM && prop.remaining.amount >= 0, "invalid reservation");
    if (prop.remaining.amount == 0) return;
    config_singleton configs(get_self(), get_self().value);
    auto conf = configs.get();
    check(conf.reserved_funds >= prop.remaining, "reservation exceeds reserved funds");
    conf.reserved_funds -= prop.remaining;
    conf.available_funds += prop.remaining;
    configs.set(conf, get_self());
    proposals.modify(prop, same_payer, [&](auto& col) { col.remaining = asset(0, TLOS_SYM); });
}

ACTION works::recoverprop(name proposal_name) {
    proposals_table proposals(get_self(), get_self().value);
    const auto& prop = proposals.get(proposal_name.value, "proposal not found");
    check(prop.status == "inprogress"_n || prop.status == "failed"_n || prop.status == "cancelled"_n ||
          prop.status == "completed"_n, "proposal is not recoverable");
    if (prop.status == "inprogress"_n) {
        check(get_milestone_status(proposal_name, prop.current_milestone) == "failed"_n &&
              (prop.current_milestone == prop.milestones || (prop.current_milestone > 1 &&
               get_milestone_status(proposal_name, prop.current_milestone - 1) == "failed"_n)),
              "proposal has no terminal failed milestone");
        proposals.modify(prop, same_payer, [&](auto& col) { col.status = "failed"_n; });
    }
    release_remaining(proposal_name);
}

ACTION works::cleanballot(name ballot_name) {
    decide::ballots_table ballots(DECIDE_N, DECIDE_N.value);
    const auto& bal = ballots.get(ballot_name.value, "ballot not found");
    check(bal.publisher == get_self(), "unexpected ballot publisher");
    check(bal.status == "closed"_n || bal.status == "cancelled"_n, "ballot is not terminal");
    proposals_table proposals(get_self(), get_self().value);
    auto index = proposals.get_index<"byballot"_n>();
    auto it = index.lower_bound(ballot_name.value);
    for (; it != index.end() && it->current_ballot == ballot_name; ++it) {
        if (it->status != "inprogress"_n) continue;
        milestones_table milestones(get_self(), it->proposal_name.value);
        check(milestones.get(it->current_milestone).status != "voting"_n, "settle milestone before cleanup");
    }
    decide::deleteballot_action del(DECIDE_N, { get_self(), ACTIVE_PERM_N });
    del.send(ballot_name);
    ballot_slots_table slots(get_self(), get_self().value);
    auto slot = slots.find(ballot_name.value);
    if (slot != slots.end()) {
        ballot_budget_singleton budgets(get_self(), get_self().value);
        auto budget = budgets.get();
        check(budget.retained > 0, "invalid retained ballot accounting");
        --budget.retained;
        budgets.set(budget, get_self());
        slots.erase(slot);
    }
}

void works::reserve_ballot_slot(name ballot_name, name payer) {
    ballot_budget_singleton budgets(get_self(), get_self().value);
    auto budget = budgets.get_or_default();
    check(budget.max_retained > 0 && budget.retained < budget.max_retained,
          "retained ballot budget exhausted or not configured");
    ballot_slots_table slots(get_self(), get_self().value);
    check(slots.find(ballot_name.value) == slots.end(), "ballot slot already retained");
    //The proposer pays for the small tracking row; the cap bounds copied ballot RAM.
    slots.emplace(payer, [&](auto& row) { row.ballot_name = ballot_name; });
    ++budget.retained;
    budgets.set(budget, get_self());
}
