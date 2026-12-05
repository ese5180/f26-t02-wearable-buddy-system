# Demo OTA build record

The [demo](https://yunzhedeng.github.io/buddyguard-web/report/#video) shows the Memfault release for **1.6.30** and T02 and T03 reporting that version. Its serial excerpt is from an earlier **1.6.29** run on T02. The table below records the signed local artifacts that match the original build logs.

## Build profile

- Board `xiao_esp32s3/esp32s3/procpu`, Zephyr revision `f80761e49401497b5ee64ee9732dc2791055ec52` and Memfault Firmware SDK revision `65f578b3bc767ffd6cbcb0cc6828992780761b84`.
- C01 enabled GNSS, haptics, Wi-Fi fleet support and the 80 MHz low-power profile. T01 through T03 additionally enabled the IMU and position reporting and used separate tag IDs.
- Each build used the 60-second fleet-metric interval and the Team 2 signing identity. The build logs record a 46,672-byte MCUboot image. The recovery and deliberate fault profiles were disabled.
- The recorded Wi-Fi heap patch and signing public-key hashes match the [patch](../../../patches/zephyr-shared-heap-lock.patch) and [public key](../../../keys/team2-signing-public.pem) in this repository.

The release builds used the isolated `--version` override. It set the application and Memfault version without editing the checked-in `firmware/VERSION`. The retained logs identify the dependency revisions, configuration and payload hashes. They do not record the BuddyGuard source commit, so the commands reproduce the recorded profiles without a claim of byte-identical binaries.

From a [configured workspace](../../en/GETTING_STARTED.md), build into new directories outside the repository. Run the tag command for IDs 1, 2 and 3, substituting the corresponding ID and directory. For the earlier release, use `1.6.29` and new directory names.

```sh
python3 scripts/build.py --role counselor --version 1.6.30 \
  --gnss --haptics --wifi --low-power --heartbeat-seconds 60 \
  --build-dir /tmp/buddyguard-1630-c01

python3 scripts/build.py --role tag --tag-id 1 --version 1.6.30 \
  --imu --gnss --haptics --tag-position --wifi --low-power --heartbeat-seconds 60 \
  --build-dir /tmp/buddyguard-1630-t01
```

## Signed payloads

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| `c01-1.6.29.signed.bin` | 974,636 | `a097ea784a91a1f6a8af1c1cc9a306c58ea1b2102a018b837a12307cd9f68f84` |
| `t01-1.6.29.signed.bin` | 971,514 | `e082f027170d70db2fc34066226d9a27118666a2a3792cbe1a576021ac24c197` |
| `t02-1.6.29.signed.bin` | 971,532 | `da24ffc789bf2ef30dcc6196836a97ac961821bba643264b0b941dc64a61e858` |
| `t03-1.6.29.signed.bin` | 971,530 | `b5430cacee1b933e954a6e25e679bc9bab00093dc0b85830f2cee02927a778ae` |
| `c01-1.6.30.signed.bin` | 974,683 | `ab25f7dd48c66b627298e145c52ac87dcd82c5bdbe0507ad3a3f459e2143c7c0` |
| `t01-1.6.30.signed.bin` | 971,547 | `4aafca9f5e06c68be344dafb1cf13ee9a7ae360a53cbd50a5f833c0819680a15` |
| `t02-1.6.30.signed.bin` | 971,546 | `78b729f55d12f2c7a7b4f720c70099971bcac1b245a5579b774f1e466e1c200d` |
| `t03-1.6.30.signed.bin` | 971,547 | `b95a5fb9dc8d685176c6fa8d64ab79cea1eeea4c2944ddafcbbd508e49b5fd98` |
