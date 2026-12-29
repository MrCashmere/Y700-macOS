// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB322FC store-size guard, after legion-y700-gen4-macos 9778fb9.
// Bind the ESP driver's seed to the whole disk backing /, never the first
// IOMedia found in the system, the APFS container size or a builder's disk.
import Foundation
import IOKit

typealias StoreFields = [String:Any]

private func positive(_ item: Any?) throws -> UInt64 {
    guard let number = item as? NSNumber, CFGetTypeID(number) != CFBooleanGetTypeID(),
          let value = UInt64(number.stringValue), value > 0 else {
        throw Refusal("missing or invalid store geometry")
    }
    return value
}

struct RootMedia: Equatable {
    let bsd: String
    let bytes: UInt64
    let entry: UInt64

    static func beneathRamBlock(_ bsd: String) throws -> [RootMedia] {
        var services: io_iterator_t = 0
        guard let matching = IOServiceMatching("NativeRamBlock"),
              IOServiceGetMatchingServices(kIOMainPortDefault,matching,&services) == KERN_SUCCESS
        else { throw Refusal("cannot enumerate NativeRamBlock") }
        defer { IOObjectRelease(services) }
        var matches: [RootMedia] = []
        while true {
            let service = IOIteratorNext(services)
            if service == 0 { break }
            defer { IOObjectRelease(service) }
            var children: io_iterator_t = 0
            try require(IORegistryEntryCreateIterator(service,kIOServicePlane,
                IOOptionBits(kIORegistryIterateRecursively),&children) == KERN_SUCCESS,
                "cannot inspect NativeRamBlock children")
            defer { IOObjectRelease(children) }
            while true {
                let child = IOIteratorNext(children)
                if child == 0 { break }
                defer { IOObjectRelease(child) }
                guard IOObjectConformsTo(child,"IOMedia") != 0,
                      registry(child,"BSD Name") as? String == bsd,
                      registry(child,"Whole") as? Bool == true else { continue }
                var id: UInt64 = 0
                try require(IORegistryEntryGetRegistryEntryID(child,&id) == KERN_SUCCESS && id != 0,
                            "missing live media identity")
                matches.append(RootMedia(bsd:bsd,bytes:try positive(registry(child,"Size")),entry:id))
            }
            try require(IOIteratorIsValid(children) != 0, "NativeRamBlock media changed")
        }
        try require(IOIteratorIsValid(services) != 0, "NativeRamBlock services changed")
        return matches
    }
}

struct StoreIdentity: Equatable {
    static let mib: UInt64 = 1 << 20
    let system: UUID
    let media: RootMedia

    // The driver hashes this header for large, empty Data seeds. The prefix is
    // for diagnostics only. All comparisons use the full logical byte count.
    var seedPrefix: String {
        var data = Data("SHNGSEED2".utf8)
        var size = media.bytes.littleEndian
        withUnsafeBytes(of:&size) { data.append(contentsOf:$0) }
        return String(digest(data).prefix(8))
    }

    static func discover(_ disk: LiveDisk) throws -> StoreIdentity {
        try disk.checkGeometry()
        return try resolve(seed:disk.seed, read:{ args in
            let data = try command("/usr/sbin/diskutil",args)
            guard let value = try PropertyListSerialization.propertyList(from:data,format:nil) as? StoreFields
            else { throw Refusal("unexpected diskutil output") }
            return value
        }, probe:RootMedia.beneathRamBlock)
    }

    static func resolve(seed: UInt64, read: ([String]) throws -> StoreFields,
                        probe: (String) throws -> [RootMedia]) throws -> StoreIdentity {
        let root = try read(["info","-plist","/"])
        guard let uuid = root["VolumeUUID"] as? String, let system = UUID(uuidString:uuid),
              let container = root["ParentWholeDisk"] as? String,
              let all = try read(["apfs","list","-plist"])["Containers"] as? [StoreFields]
        else { throw Refusal("cannot identify mounted APFS root") }
        let found = all.filter { $0["ContainerReference"] as? String == container }
        guard found.count == 1,
              let stores = found[0]["PhysicalStores"] as? [StoreFields], stores.count == 1,
              let part = stores[0]["DeviceIdentifier"] as? String,
              part.range(of:"^disk[0-9]+s2$",options:.regularExpression) != nil,
              (found[0]["DesignatedPhysicalStore"] as? String ?? part) == part
        else { throw Refusal("missing, ambiguous or unexpected APFS root store") }
        let partition = try read(["info","-plist",part])
        guard let whole = partition["ParentWholeDisk"] as? String, whole+"s2" == part,
              partition["DeviceIdentifier"] as? String == part else {
            throw Refusal("root store is not partition 2 of its parent")
        }
        let matches = try probe(whole)
        guard diskSizes.contains(seed), matches.count == 1,
              matches[0].bsd == whole, matches[0].entry != 0, matches[0].bytes == seed else {
            throw Refusal("NativeRamBlock root does not match Y700DiskBytes")
        }
        return StoreIdentity(system:system,media:matches[0])
    }

    func confirm(_ current: StoreIdentity) throws {
        try require(self == current, "root volume, media or store size changed")
    }

    // FC image/system_disk.py reserves 1 MiB at each end, plus 1 GiB for
    // iBoot. Only calibrate a separate scan copy, never a live disk or BOOT.
    func scan(_ bytes: Data, adjust: Bool) throws -> Data {
        let unit = Self.mib
        guard var layout = try JSONSerialization.jsonObject(with:bytes) as? StoreFields,
              let isc = layout["isc"] as? StoreFields, var main = layout["main"] as? StoreFields,
              let volumes = main["volumes"] as? [StoreFields],
              try positive(isc["offset"]) == unit, try positive(isc["size"]) == 1024*unit,
              try positive(main["offset"]) == 1025*unit,
              diskSizes.contains(media.bytes) else { throw Refusal("invalid FC disk layout") }
        let roots = volumes.filter { ($0["role"] as? NSNumber)?.stringValue == "1" }
        guard roots.count == 1, try positive(roots[0]["role"]) == 1,
              let id = roots[0]["uuid"] as? String, UUID(uuidString:id) == system
        else { throw Refusal("system volume UUID does not match this tablet") }
        let size = try positive(main["size"])
        try require(size % unit == 0, "unaligned system container")
        let total = size / unit + 1026
        if let mib = layout["size_mib"] {
            try require(try positive(mib) == total, "contradictory disk.json geometry")
        }
        if !adjust {
            try require(total == media.bytes / unit, "disk.json belongs to a different capacity")
            return bytes
        }
        layout["size_mib"] = media.bytes / unit
        main["size"] = media.bytes - 1026*unit
        layout["main"] = main
        return try JSONSerialization.data(withJSONObject:layout,options:[.prettyPrinted,.sortedKeys])
    }
}
