//! V13: a trailer goes with the truck: no one who touches it gets it while the truck has a driver, and it passes to who
//! takes the wheel next.
use super::{at, Conditions, World};
use vimp_proto::{appearance, blob, read_tow, tow, Pose, ENTITY_VEHICLE, F_VEHICLE, NODE_APPEARANCE, NODE_TOW, TOW_HOOK, TOW_TRAILER};

#[test]
fn a_trailer_goes_with_who_drives_the_truck() {
    goes_with_the_truck(TOW_TRAILER);
}

/// The same for a car on a tow truck's hook: how it is held reaches the others too, and who comes later.
#[test]
fn a_car_on_the_hook_goes_with_who_drives_the_tow_truck() {
    goes_with_the_truck(TOW_HOOK);
}

fn goes_with_the_truck(how: u8) {
    for seed in 1..=6 {
        let mut w = World::new(Conditions::bad(0.30), seed);
        let (a, b, seer) = (w.add("A"), w.add("B"), w.add("Seer"));
        for i in [a, b, seer] {
            w.cl[i].hello_vehicles();
        }
        w.cl[a].claim(1, ENTITY_VEHICLE);
        w.cl[a].claim(2, ENTITY_VEHICLE);
        // Everyone stands by; who has the truck and the trailer keeps saying where they are.
        let stand = |w: &mut World, cars: Option<(u16, u16)>, ms| {
            w.run(ms, |w| {
                for i in 0..w.cl.len() {
                    w.walk(i, at(1.0 + i as f32));
                    let Some((truck, trailer)) = cars else { continue };
                    for (net, x) in [(truck, 0.0), (trailer, -8.0)] {
                        if w.cl[i].driving.contains_key(&net) || w.cl[i].mine.values().any(|n| *n == net) {
                            let now = w.now;
                            let flags = if net == truck && w.cl[i].driving.contains_key(&net) { F_VEHICLE } else { 0 };
                            w.cl[i].send_vehicle_move(net, Pose { pos: [x, 0.0, 0.0], flags, ..Pose::default() }, now);
                        }
                    }
                }
            });
        };
        stand(&mut w, None, 3_000);
        let (truck, trailer) = (w.cl[a].mine[&1], w.cl[a].mine[&2]);
        let cars = Some((truck, trailer));
        // A networked script spawn already has a model and a pose before anybody takes the wheel.
        let model = appearance(42, 0);
        w.cl[a].set_node(trailer, NODE_APPEARANCE, model.clone());
        stand(&mut w, cars, 3_000);
        for i in [b, seer] {
            let waiting = &w.cl[i].remotes[&trailer];
            assert_eq!(waiting.nodes[&NODE_APPEARANCE].1, model, "seed {seed}: waiting at the depot");
            assert_eq!(waiting.timeline.at(waiting.timeline.last_t().unwrap()).unwrap().pos[0], -8.0, "seed {seed}: trailer position");
            assert!(!w.cl[i].remotes[&truck].nodes.contains_key(&NODE_TOW), "seed {seed}: still unhitched");
        }
        w.cl[a].request_seat(truck, -1, true);
        w.cl[a].set_node(truck, NODE_TOW, tow(trailer, how));
        stand(&mut w, cars, 4_000);
        // B walks into the trailer: it stays A's.
        w.cl[b].send_blob(blob::KIND_PUSH, &blob::push(trailer));
        stand(&mut w, cars, 3_000);
        assert!(!w.cl[b].driving.contains_key(&trailer), "seed {seed}: taken off the hitch");
        let says = |w: &World, i: usize| w.cl[i].remotes[&truck].nodes.get(&NODE_TOW).and_then(|n| read_tow(&n.1));
        assert_eq!((says(&w, b), says(&w, seer)), (Some((trailer, how)), Some((trailer, how))), "seed {seed}");
        // A gets out, B takes the wheel and asks for the trailer once a second, as tow.h does.
        w.cl[a].request_seat(truck, -1, false);
        stand(&mut w, cars, 3_000);
        w.cl[b].request_seat(truck, -1, true);
        for _ in 0..6 {
            stand(&mut w, cars, 1_000);
            if !w.cl[b].driving.contains_key(&trailer) {
                w.cl[b].send_blob(blob::KIND_PUSH, &blob::push(trailer));
            }
        }
        assert!(w.cl[b].driving.contains_key(&truck) && w.cl[b].driving.contains_key(&trailer), "seed {seed}: B has both");
        assert_eq!(says(&w, seer), Some((trailer, how)), "seed {seed}: and it still tows it");
        w.cl[b].set_node_after(truck, NODE_TOW, tow(0, TOW_TRAILER));
        stand(&mut w, cars, 2_000);
        assert_eq!(says(&w, seer), Some((0, TOW_TRAILER)), "seed {seed}: unhooked by its new driver");
        assert_eq!(w.cl[seer].remotes[&trailer].nodes[&NODE_APPEARANCE].1, model, "seed {seed}: same trailer after release");
    }
}
