// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

// Derived from Quartermaster v1.5.9 (e294de0), GPL-3.0. See docs/credits.md.
    if (s.fox) {
        return {T::HACKER, strong, "Dragon fox training beacon; unauthenticated, not a threat", true};
    }
    if (drone) {
        return {T::DRONE, strong, "decoded Remote ID broadcast; position and identity self-reported"};
    }
    if (s.axon_bwc) {
        return {T::AXON, strong, "BWCDEVICE body-camera payload marker; spoofable, recording unknown"};
    }
    if ((s.axon_company || s.axon_service)) {
        return {T::AXON, strong, "Axon/TASER company or member service ID; model/recording unknown"};
    }
    if (s.flock_service) {
        return {T::FLOCK, strong, "Flock accessory 128-bit service; camera presence unverified"};
    }
    if ((s.xuntong && (battery || numeric))) {
        return {T::FLOCK, medium, "Xuntong company + Flock battery name"};
    }
    if ((s.xuntong && (!name[0] || fs || match.type == T::FLOCK))) {
        return {T::FLOCK, medium, "Xuntong company ID of a Flock battery; camera unverified"};
    }
    if (battery) {
        return {T::FLOCK, medium, "Flock battery name; spoofable, camera unverified"};
    }
    if (((s.lux || s.meta) && s.meta_service)) {
        return {T::META, medium, "Meta/Luxottica + Meta service composite; recording unknown"};
    }
    if ((s.snap && s.snap_service)) {
        return {T::META, medium, "Snap company + FE45 service; model/recording unknown"};
    }
    if (s.heycyan) return {T::META, medium, "HeyCyan camera glasses service; recording unknown"};
    if (s.camera) return {T::CAMERA, strong, s.camera};
    if (s.raven) {
        return {T::RAVEN, raven_services == 31 ? strong : medium, "exact Raven research service; spoofable, field validation pending"};
    }
    if ((s.biscuit && namedPrefix(low, "biscuit"))) {
        return {T::HACKER, medium, "Biscuit name + service; Pro/Ultra model unverified"};
    }
    if (s.lovense) {
        return {T::ADULT, strong, "Lovense-type toy service; heard, never contacted"};
    }
    if (s.lovespouse) return {T::ADULT, strong, "LoveSpouse app/radio command; heard, never contacted"};
    if (s.toy) return {T::ADULT, medium, s.toy};
    if (s.lovense_maker) return {T::ADULT, medium, "Lovense maker data; spoofable"};
    if (s.svakom) return {T::ADULT, medium, "Svakom maker data; spoofable"};
    if (adultName(name)) {
        return {T::ADULT, medium, "adult toy name; spoofable"};
    }
    if (s.uart && loveName(name)) return {T::ADULT, medium, "Lovense-style name + serial service; spoofable"};
    if (s.kiiroo && (!strcmp(name,"Cliona") || !strcmp(name,"Pearl3") || !strcmp(name,"Pearl 3") ||
        !strcmp(name,"Pulse Interactive") || !strcmp(name,"Rey")))
        return {T::ADULT, medium, "Kiiroo name + its service; spoofable"};
    if ((s.realtek && starts(name, "SF "))) {
        return {T::ADULT, medium, "Satisfyer name + its chip maker ID; spoofable"};
    }
    if (karrName(name)) return {T::KARR, medium, "KARR Security module name; dealer-fitted car alarm, spoofable"};
    if (s.smarttag) {
        return {T::SAMSUNG_TAG, strong, "Samsung FD5A service; owner and model unknown"};
    }
    if (s.google) {
        return {T::GOOGLE_TAG, strong, "Find Hub 40/41 frame and valid EID length; owner unknown"};
    }
    if (s.chipolo) {
        return {T::GOOGLE_TAG, medium, "Chipolo identifier; network/model/owner unverified"};
    }
    if (s.tile) {
        return {T::TILE, strong, "Tile-assigned service; owner unknown"};
    }
    if (s.findmy) {
        return {T::AIRTAG, medium, "Find My protocol; may be AirTag or another accessory"};
    }
    if (s.findmy_near) {
        return {T::AIRTAG, weak, "Find My near-owner frame; AirTag or Find My accessory with its owner"};
    }
    if (s.dult) {
        return {T::GOOGLE_TAG, medium, "DULT tracker service; owner unknown"};
    }
    if (s.flipper) {
        return {T::HACKER, strong, "Flipper Zero service 3081-3083; activity unverified"};
    }
    if (s.ibeacon) {
        return {T::IBEACON, s.ibeacon_extra ? weak : strong, "iBeacon format; common benign proximity beacon"};
    }
    if (s.siri) {
        return {T::LISTENER, strong, "Apple Hey Siri advert (HomePod class); spoofable"};
    }
    if (s.sonos) {
        return {T::LISTENER, medium, "Sonos company or service ID; speaker with microphones"};
    }
    if (s.airtag_unpaired) {
        return {T::AIRTAG, medium, "Apple pairing advert with AirTag model 0x0055; unpaired or reset AirTag"};
    }
    if ((s.serial && match.type == T::UNKNOWN)) {
        return {T::SKIMMER, weak, "serial service; common benign module, not proof of a skimmer"};
    }
    if ((s.lux && match.type == T::UNKNOWN)) {
        return {T::META, weak, "Luxottica company only; product unverified"};
    }
    if (((s.snap || s.snap_service || s.meta || s.vuzix) && match.type == T::UNKNOWN)) {
        return {T::META, weak, "Glasses-vendor identifier; model/recording unverified"};
    }
    if (match.type == T::UNKNOWN) {
        if (s.meta_service) {
            return {T::META, weak, "Meta service only; glasses/recording not established"};
        }
        if (s.xuntong) {
            return {T::FLOCK, weak, "Xuntong module company; camera or battery unverified"};
        }
        if (s.google_service) {
            return {T::GOOGLE_TAG, weak, "FEAA shared with Eddystone beacons; Find Hub tracker unverified"};
        }
        if (s.drone_service) {
            return {T::DRONE, weak, "FFFA service; no valid aircraft Remote ID decoded"};
        }
        if (s.apple_pairing) {
            return {T::AIRTAG, weak, "Apple advert of an AirTag size; may be another Find My accessory"};
        }
    }
