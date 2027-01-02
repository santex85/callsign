#include "words.hpp"

namespace callsign::viewer {

std::string_view word(ActionKind v) {
    switch (v) {
        case ActionKind::Wait: return "ждать";
        case ActionKind::MoveTo: return "перейти";
        case ActionKind::ChangeStance: return "сменить позу";
        case ActionKind::Peek: return "выглянуть";
        case ActionKind::Shoot: return "стрелять";
        case ActionKind::Reload: return "перезарядить";
        case ActionKind::ThrowGrenade: return "бросить гранату";
        case ActionKind::BandageSelf: return "перевязать себя";
        case ActionKind::BandageOther: return "перевязать раненого";
    }
    return "?";
}

std::string_view word(ActionPhase v) {
    switch (v) {
        case ActionPhase::Running: return "делает";
        case ActionPhase::Done: return "закончил";
        case ActionPhase::Failed: return "не вышло";
        case ActionPhase::Interrupted: return "прервано";
    }
    return "?";
}

std::string_view word(Argument v) {
    switch (v) {
        case Argument::Threat: return "угроза";
        case Argument::State: return "состояние";
        case Argument::Character: return "характер";
        case Argument::Order: return "приказ";
        case Argument::RiskLimit: return "предел риска";
        case Argument::Trust: return "доверие к командиру";
        case Argument::Knowledge: return "что знает";
        case Argument::Supplies: return "патроны и припасы";
        case Argument::Cover: return "укрытие";
    }
    return "?";
}

std::string_view word(Stance v) {
    switch (v) {
        case Stance::Standing: return "стоит";
        case Stance::Crouching: return "пригнулся";
        case Stance::Prone: return "лежит";
    }
    return "?";
}

std::string_view word(Condition v) {
    switch (v) {
        case Condition::Active: return "в строю";
        case Condition::Incapacitated: return "тяжело ранен";
        case Condition::Dead: return "убит";
    }
    return "?";
}

std::string_view word(FearStage v) {
    switch (v) {
        case FearStage::Composed: return "собран";
        case FearStage::SelfFocused: return "думает о себе";
        case FearStage::Apathetic: return "апатия";
    }
    return "?";
}

std::string_view word(OrderKind v) {
    switch (v) {
        case OrderKind::None: return "нет приказа";
        case OrderKind::Take: return "занять";
        case OrderKind::Hold: return "удерживать";
        case OrderKind::Cover: return "прикрывать";
        case OrderKind::Scout: return "разведать";
        case OrderKind::Rescue: return "спасти";
        case OrderKind::Withdraw: return "отойти";
    }
    return "?";
}

std::string_view word(OrderReason v) {
    switch (v) {
        case OrderReason::None: return "";
        case OrderReason::NoEnemyKnown: return "врага не знает, ведёт всех к цели";
        case OrderReason::PinEnemy: return "сначала прижать врага огнём";
        case OrderReason::EnemyQuiet: return "враг притих, можно сделать рывок";
        case OrderReason::CoverBound: return "прикрыть рывок остальных";
        case OrderReason::Approach: return "подойти скрытно, пока враг не видит";
        case OrderReason::WatchThere: return "враг оттуда, держать место и смотреть туда";
        case OrderReason::Leave: return "дальше нельзя, отходим";
        case OrderReason::Sector: return "держать свой сектор";
        case OrderReason::MainThreat: return "все огонь по главной угрозе";
        case OrderReason::Replace: return "встать на место выбывшего";
        case OrderReason::NewPlace: return "отсюда не достать, сменить место";
        case OrderReason::SaveAmmo: return "патронов мало, только смотреть";
        case OrderReason::Aid: return "помочь раненому";
        case OrderReason::Settle: return "бой стих, закрепиться и наблюдать";
        case OrderReason::GoStraight: return "замысел: идти прямо к окопу, пока другие держат врага огнём";
        case OrderReason::FlankLeft: return "замысел: обойти слева на карте, пока другие держат врага огнём";
        case OrderReason::FlankRight: return "замысел: обойти справа на карте, пока другие держат врага огнём";
        case OrderReason::HoldForFlank: return "держать врага огнём, пока свои идут к окопу";
        case OrderReason::BreakIn: return "врываться в окоп";
        case OrderReason::ChangeWay: return "этот подход не вышел, отойти и попробовать другой";
        case OrderReason::MinedWay: return "на подходе растяжки, отойти и попробовать другой";
        case OrderReason::JoinTrench: return "свои уже в окопе, идти к ним безопаснее, чем лежать здесь";
        case OrderReason::MeetThem: return "замысел: к окопу кто-то подходит, собраться там и ждать его";
        case OrderReason::SealTrench: return "замысел: враг в окопе, перекрыть его с этой стороны";
        case OrderReason::GatherOwn: return "замысел: не оставаться одному, отойти к своим";
        case OrderReason::ThrowOut: return "замысел: их мало, нас рядом хватает, выбить из окопа";
        case OrderReason::Player: return "так велел игрок";
    }
    return "?";
}

std::string_view word(Motive v) {
    switch (v) {
        case Motive::None: return "";
        case Motive::Bold: return "смелый: видит шанс там, где другой видит опасность";
        case Motive::Cautious: return "осторожный: другой бы рискнул";
        case Motive::Novice: return "неопытный: другого не придумал";
        case Motive::Veteran: return "опытный: знает то, о чём другой не подумал бы";
        case Motive::Afraid: return "растерян: в спокойном состоянии решил бы иначе";
        case Motive::Lived: return "под впечатлением: ";
    }
    return "?";
}

std::string_view word(MomentKind v) {
    switch (v) {
        case MomentKind::FriendFell: return "упал товарищ";
        case MomentKind::CommanderFell: return "упал командир";
        case MomentKind::EnemyFell: return "видел, как упал враг";
        case MomentKind::BoundWorked: return "перебежка удалась";
        case MomentKind::WayFailed: return "атака сорвалась";
        case MomentKind::TookPlace: return "взяли место или отбили врага";
        case MomentKind::EnemyBrokeIn: return "враг в нашем окопе";
        case MomentKind::Voice: return "голос командира";
    }
    return "?";
}

std::string_view word(RiskLimit v) {
    switch (v) {
        case RiskLimit::SparePeople: return "беречь людей";
        case RiskLimit::Normal: return "обычный риск";
        case RiskLimit::AtAnyCost: return "любой ценой";
    }
    return "?";
}

std::string_view word(BodyRegion v) {
    switch (v) {
        case BodyRegion::Head: return "голова";
        case BodyRegion::Torso: return "туловище";
        case BodyRegion::Arm: return "рука";
        case BodyRegion::Leg: return "нога";
    }
    return "?";
}

std::string_view word(Material v) {
    switch (v) {
        case Material::Soil: return "земля";
        case Material::Wood: return "дерево";
        case Material::Brick: return "кирпич";
        case Material::Concrete: return "бетон";
        case Material::Metal: return "металл";
        case Material::Foliage: return "листва";
    }
    return "?";
}

std::string_view word(Protection v) {
    switch (v) {
        case Protection::Parapet: return "бруствер";
        case Protection::Trench: return "окоп";
        case Protection::Overhead: return "крыша";
        case Protection::Concealment: return "маскировка";
        case Protection::StandStill: return "не двигаться";
        case Protection::GoAround: return "обойти";
        case Protection::Smoke: return "дым";
        case Protection::Net: return "сеть";
        case Protection::Jamming: return "глушение";
    }
    return "?";
}

std::string_view word(CanRespond v) {
    switch (v) {
        case CanRespond::No: return "нельзя";
        case CanRespond::Rarely: return "редко";
        case CanRespond::Sometimes: return "иногда";
        case CanRespond::Yes: return "можно";
    }
    return "?";
}

}  // namespace callsign::viewer
