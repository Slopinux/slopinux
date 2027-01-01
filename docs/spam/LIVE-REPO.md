# Live SPAM test repositories

The original `main` endpoint and its archives were retired on 2026-12-20.
`core`, `extra`, `community` and `dev` are independent repositories at
`https://spam.piwo.ovh/<name>`. For the standalone
[slophello](https://github.com/Slopinux/slophello) package, use `dev`:

```sh
cp -L /etc/ssl/certs/GTS_Root_R4.pem ~/gts-root-r4.pem
chmod 0444 ~/gts-root-r4.pem
spam repo add dev https://spam.piwo.ovh/dev --root-sha256 c0254defa77f37ade7dad314b0b9c920fba4cd34678e47c3a66a501711fb5fc1 --ca ~/gts-root-r4.pem
spam update
spam install slophello
```

## Contents of `dev`

Checked with a `spam` client on 2027-01-01 (targets version 25). `community` is empty.

| Package | Archive SHA-256 | Publisher key |
|---|---|---|
| `sled` 0.1.0, also as a recipe | `ce9da8c1a6bda0dcafb550c8485e36c8d27491b27efb5f0b15287d0002eeb4f7` | `3a9dc2f8…` |
| `slophello` 1.0.0 | `31d934339ef2741e2e44397450e35ff000fa3283cefdb6e09d9e287d31d0c5eb` | `090553d0…` |
| `slophello` 1.0.1, also as a recipe | `caf0c837d362ab5a834ea546c57096a6815fc8c766df03972b6059c67aea6d56` | `090553d0…` |
| `slophello` 1.0.2, also as a recipe | `e223c07bd8673a8b9ac653054be22b1fe3831034d5724f54c3467ff7836d845f` | `3a9dc2f8…` |
| `slopcc` 0.1.0, without `cc` | `b8a192107775677b9c24dca4f5f0a0ba7d5591b9d20b155c8b4e0272b4dbc7df` | `10938817…` |
| `slopcc` 0.1.1, the first with `cc` | `2bcd47c6bdab241df30f297fa2e6825feceddeee3c5eafe61a1b857a41899e5d` | `3a9dc2f8…` |
| `slopcc` 0.1.2, also as a recipe | `2e21d25085d675a0edbf16e39b9c2f609762bfedd2afc3dd930f9b5814627c27` | `3a9dc2f8…` |
| `slopcc` 0.1.3, also as a recipe | `cb4afd4e451f0474377e984ad0a7756545f4dc476c75aac6e09325481fb2a081` | `3a9dc2f8…` |
| `slopcc` 0.2.0, also as a recipe, without the C library | `aa17716defe8f76d156a49df48993b49b17e8d9a8031028cbd8ba94ec2c5c78e` | `3a9dc2f8…` |
| `slopcc-bootstrap` 0.1.0 | `39cec91f583079ee5c35ee57115ea21b18bdcf2ef4c51db305f4a5742e0fd475` | `3a9dc2f8…` |
| `slopcc-bootstrap` 0.1.1 | `a080beb560de083bf418ca2193c4fa5b9212fb916124c715bdb04ad84426319b` | `3a9dc2f8…` |
| `slopcc-bootstrap` 0.1.2 | `21644f19353696f9e6b3e0eaebe4563b8a5cd3545784c02b94f659f50f39d803` | `3a9dc2f8…` |
| `slopbase` 0.1.0, without files | `5816929faff785447bf67f1320b43d0228636ded0ef1c529ef34358519f1d976` | `3a9dc2f8…` |
| `slopbase` 0.1.1, without files | `2615453facd644b9659aa1bb546a7884483f04a6aa0ce998e87ba675cf45b5b3` | `3a9dc2f8…` |
| `slopbox` 0.1.1, also as a recipe | `e9312032001bf26c49b349cbe4d8917c212d36957d0cf949360567b4484cac39` | `3a9dc2f8…` |
| `slopbox` 0.1.2, also as a recipe | `a2a75734fc301be50093cf2b47081f1b097412a1a5a5a31d967b512c488825cc` | `3a9dc2f8…` |
| `slopbox` 0.1.3, also as a recipe | `d914cdf979cec988a0a5b00737b151180cdd500e72d04e94a0412685b03cb635` | `3a9dc2f8…` |
| `slopbox` 0.1.4, also as a recipe | `091440a404b677e747c536811911bd2901405e7ce136a355f56433836c30f071` | `3a9dc2f8…` |
| `slopcrypto` 0.1.0, also as a recipe | `479aad35524fb644043ecdbafb592408407c2945bc7f2aed755f701a8bb6d106` | `3a9dc2f8…` |
| `slopctl` 0.1.1, also as a recipe | `631242e3e4eba9b2c19e8e6a9af40d2cedda96f714b123d73544840c6cacd8fd` | `3a9dc2f8…` |
| `slopctl` 0.1.2, also as a recipe | `2da34473ff779bd2027ea0ca18f9e1d0d1fc8c5de848cd567b789e41cde4db7e` | `3a9dc2f8…` |
| `slopdisk` 0.1.0, also as a recipe | `40ec72bd0c1e6ae6886b60fbaf9898d6fd820cf6d7cc2d308726dc32bad3afdd` | `3a9dc2f8…` |
| `slopdisk` 0.1.1, also as a recipe | `9b3e86a375f20669b1bddc4186757854ecce6cbfbe7e311591cf8d3c8245f2c5` | `3a9dc2f8…` |
| `slopfetch` 0.1.3, also as a recipe | `82ee67956b99f52606e8a8d56d1797ee6a6ab54cd1afd85d88831d2115576902` | `3a9dc2f8…` |
| `slopfetch` 0.1.4, also as a recipe | `37d39032aa904fcdacad04169b2aa3c11bf7f06a95132d52a0dc210020644422` | `3a9dc2f8…` |
| `slopfetch` 0.1.5, also as a recipe | `09580b8c221469b72d92643a44434d1e3a92a1fbdbfc5d37b00525035ae915d1` | `3a9dc2f8…` |
| `slopfetch` 0.1.6, also as a recipe | `c58cd2276ca343e554320c76497e765e7aefbd67b3c7a2240f4cd4ea92ae68aa` | `3a9dc2f8…` |
| `slopgfx` 0.1.1, also as a recipe | `54946871ec45c8027b32ae46f28e27ccc253f5d78c6f6911f05a9e5b460a4130` | `3a9dc2f8…` |
| `slopgfx` 0.1.2, also as a recipe | `d4914348b1b880cb70f3dc6dbf429c0a0acc8a89de9cff4a2bee252041c78234` | `3a9dc2f8…` |
| `slopinit` 0.1.1, also as a recipe | `3e42bf2d283559e5a83d23dbd642a89e5ab2dcc53ef2e453daabebe542da060f` | `3a9dc2f8…` |
| `slopinit` 0.1.2, also as a recipe | `0f0c0a13b2336bb76e25f79e27ab03e21cc95bf4cc7a5762c7aae8e2fa467c18` | `3a9dc2f8…` |
| `slopinstall` 0.1.0, also as a recipe | `e9948c219edd83d959b8a4458b53d8e3e0849b807c61b6aed9a51ca775905d4b` | `3a9dc2f8…` |
| `slopinstall` 0.2.0, also as a recipe | `9699b6817f8852455b006f4060ae8a7d4dbdd57d343594d34b9066f5b060f518` | `3a9dc2f8…` |
| `slopinstall` 0.2.1, also as a recipe | `d24e57a81d694d7a45665379de069c73332e15a90d3940eb405bc305262b9ea2` | `3a9dc2f8…` |
| `slopinstall` 0.3.0, also as a recipe | `24247efde579f7b0c4eba1f3eb5bad6b881ddc39e7a0a5abb07b0c1953efa7bd` | `3a9dc2f8…` |
| `sloplibc` 0.1.0, also as a recipe | `923907db84d95f64131ad1219970fa2e70383f8850b239a2507d56a2aa143d7f` | `3a9dc2f8…` |
| `sloplibc` 0.1.1, also as a recipe | `fd391ab8181f46c1c691490cd7ea49f5fd4938a3c728b364d06dd06cb63fbd27` | `3a9dc2f8…` |
| `sloplog` 0.1.1, also as a recipe | `dbe03452ad3c80bad71e61209656b371a5767b57424b015de579444f504f13b3` | `3a9dc2f8…` |
| `sloplog` 0.1.2, also as a recipe | `7083cfc9e0c0fd764337982007d45d58c82a63ef5868248ac7594c643fef1d12` | `3a9dc2f8…` |
| `sloplogd` 0.1.1, also as a recipe | `4de4021751158856924b83ada6765325f6f36887f485e47fc38d8fa331c6fc56` | `3a9dc2f8…` |
| `sloplogd` 0.1.2, also as a recipe | `eaffc23675b831d57082022eba37a86fc09029f16ce3f7b583cbbf4b1ef5e41c` | `3a9dc2f8…` |
| `slopmatrix` 0.1.0, also as a recipe | `67c70cd5866b98ff1c7c03c533b633683df45b35adb4c309a5b04a91cf86b57d` | `3a9dc2f8…` |
| `slopmatrix` 0.1.1, also as a recipe | `22de5070455e04b9c9ad8a90474d9f071109c060f3e56b0a75e077540ff72004` | `3a9dc2f8…` |
| `slopmatrix` 0.1.2, also as a recipe | `752a17a197392f317c1b500189e597a8cac0248532a6b43f743769b6ea8de116` | `3a9dc2f8…` |
| `slopnet` 0.1.1, also as a recipe | `8c4dff241e4d26f474fb812e64b7491d05e3926b9595e09adfced684c937f62f` | `3a9dc2f8…` |
| `slopnet` 0.1.2, also as a recipe | `44e2533a56a2bec18beee94ed9f664816b8622510c5ea4c90007acc6af7f2200` | `3a9dc2f8…` |
| `slopsetup` 0.1.0, also as a recipe | `9bb430093cf2b035c74d50d4369e1b2e1416393361d91c04dbde7187fc5f9f8e` | `3a9dc2f8…` |
| `slopsetup` 0.1.1, also as a recipe | `dc4eb758df60c8094d96784e7a264dac35feb1cec8f6755c0afe5fe93a795bd4` | `3a9dc2f8…` |
| `slopsh` 0.1.1, also as a recipe | `30378849ca615a72522a8c8d52a1ebbdb49533df6ea4a748d7700daef29f3f42` | `3a9dc2f8…` |
| `slopsh` 0.1.2, also as a recipe | `c0ed5528a1e40173acf8f252a2a4d7ac6a0cb7b710160e6e02ed5c7df1009cf2` | `3a9dc2f8…` |
| `slopuser` 0.1.1, also as a recipe | `8b6af7c017798ec0372ade252cca485f6c1434dfba9bcebd6775ff733e9231f7` | `3a9dc2f8…` |
| `slopuser` 0.1.2, also as a recipe | `b103c84a7d2b8c3f30a582fa777d4ad92c8b77b5980dcd871cbc070f4bf65c9c` | `3a9dc2f8…` |
| `spam` 0.1.1 | `8a5e5a4534fdaf43da64fdd5776fc203e2b605114cb9e40cbfcc8b60904f476b` | `3a9dc2f8…` |
| `spam` 0.2.0 | `6c1927cc1e02f8cb67e040f9a769f7368af0dd1e1f5f9ace45b948350352e090` | `3a9dc2f8…` |
| `spam` 0.2.1 | `a34ffea8b0d228967f1e023122134aae24d3e42fbba77aa00ee6cac3f069d831` | `3a9dc2f8…` |
| `spam` 0.2.2 | `868d8afc311f366b1f71fabe73915c87ebbe874c6660cde0df62ac225e1917dc` | `3a9dc2f8…` |
| `spam` 0.3.0 | `49e6ed0ca1be0726437e8ec90d49591da0611356a7f230069472e5af801233df` | `3a9dc2f8…` |

`slopfetch` is the first program released from a repository of its own that was made with the
SDK: the tag `v0.1.3` in [Slopinux/slopfetch](https://github.com/Slopinux/slopfetch). On the day of
its release an ordinary user in QEMU built it from the recipe with `slopcc` 0.1.1 from `dev`, and
installed and ran the published package. `slopmatrix` 0.1.0, the tag `v0.1.0` in
[Slopinux/slopmatrix](https://github.com/Slopinux/slopmatrix), was released and tested the same way on
2026-12-27. It never was in this repository.

`slopcc` 0.1.2 is the first with `slopio.h` and `slop_write_all`, and the first from its own repository:
the tag `v0.1.2` in [Slopinux/slopcc](https://github.com/Slopinux/slopcc). The twelve recipes that D-277
names ask for it; those of `slopfetch`, `slophello` and `slopmatrix` build with 0.1.1 too. On the day of
its release, 2026-12-27, an ordinary user in QEMU upgraded 0.1.1 to it, went back, and built it from its
recipe: the five tools, the library and `start.o` had the bytes of the published package. With it the
recipes of `sloplogd` 0.1.1 and `slopmatrix` built too.

`slopbox`, `slopgfx`, `sloplogd`, `slopnet` and `slopsh` 0.1.1 are the first releases of these programs from
their own repositories, each the tag `v0.1.1` there. Version 0.1.0 of each is in `core`, made here. On the
day of the release, 2026-12-27, an ordinary user in QEMU installed and verified all five, built them from
their recipes with `slopcc` 0.1.2, and ran them in both builds, except for `sloplogd`: that is a service of
root, and its own repository's boot test runs it. A user who has both channels gets the version of the one
that was added first (D-091). So 0.1.1 was no update for 0.1.0 from `core` until `core` had it too.

`slopinit` and `sloplog` 0.1.1 followed on 2026-12-28 in the same way, and `sloplibc` 0.1.0, the first
package of the C library. An ordinary user in QEMU installed and verified the three and built them from their
recipes. The `slopinit` from its recipe had the bytes of the one that had booted as PID 1 before the release.
All 54 files of `sloplibc` from its recipe were those of the published package, and a program that `slopcc`
0.1.2 built with it ran. `slopcc` up to 0.1.2 has these files too, so SPAM refuses to install both in one
profile (D-261).

`slopctl`, `spam` and `slopmatrix` 0.1.1 followed the same day, the first two for the first time from their own
repositories. In QEMU an ordinary user upgraded `slopmatrix` 0.1.0, installed and verified the three, and built
`slopctl` and `slopmatrix` from their recipes; both builds of each then ran as root. `spam` has no recipe
(D-167). Before the release the new `spam` had worked on a profile that 0.1.0 had made, and 0.1.0 on that
profile afterwards.

`slopsetup` and `slopinstall` 0.1.0 followed the same day, the first releases under these names (D-279). An
ordinary user in QEMU installed and verified both and built them from their recipes: the programs had the
expected bytes. Each stops with status 1 if it is not PID 1.

`spam` 0.2.0 and `slopdisk` 0.1.0 came on the same evening: they have what the installation from packages
needs (D-284). An ordinary user in QEMU installed and verified both and built `slopdisk` from its recipe. `spam` 0.2.0
went on with the profiles of 0.1.1, and 0.1.1 worked on them after a rollback.

Then `slopcrypto` 0.1.0, the first package of the cryptographic library, and `slopbox` 0.1.2, whose `cp` keeps the
mode of a file ([#601](https://github.com/Slopinux/slopinux/issues/601)). An ordinary user in QEMU upgraded
`slopbox` and went back, and built both from their recipes. The library had the bytes of the published one. Its
recipe names exactly `slopcc` 0.1.2 (slopcrypto-001). Nobody has reviewed the cryptography independently.

On 2026-12-29 the last three followed that the installation from packages needs (D-284): `slopuser` 0.1.1, the
first release from its own repository, `slopinstall` 0.2.0, the script, and `slopbase` 0.1.0, made here (the
tag `slopbase-v0.1.0`). An ordinary user in QEMU installed and verified the first two and built them from
their recipes; `slopuser` needs `slopcrypto` for that. As root both builds of `slopuser` refused to give a new
account the home directory of a deleted one ([#595](https://github.com/Slopinux/slopinux/issues/595)).
`spam bootstrap` filled an empty directory with `slopbase` and the ten packages that it names, all from `dev`.
The script itself runs only on the medium: `run-test-medium` tests it there with the same file.

`spam` 0.2.1 came on the same night. It fixes `spam import` and `spam upgrade`, which could install a second version
of a package that another one of the same request needs ([Slopinux/spam#7](https://github.com/Slopinux/spam/issues/7)).
In QEMU an ordinary user went from 0.2.0 to it, back and forward again. An import of `slopbase` and three of its
packages gave eleven packages with one version each, while 0.2.0 installed `slopbox` twice. The program is byte
for byte that of CI.

On the same day followed `slopfetch` 0.1.4, then 0.1.5, which counts only the installed packages
(slopfetch-001 there), `slopbox` 0.1.3, whose `mv` moves files to another file system
([Slopinux/slopbox#5](https://github.com/Slopinux/slopbox/issues/5)), and `slopcc` 0.1.3 with `slopcc-bootstrap`
0.1.1, both made with SDK 4. Their files are those of 0.1.2 and 0.1.0, byte for byte. An ordinary user in QEMU
upgraded `slopbox`, `slopcc` and `slopfetch` together and went back, and built all three from their recipes. The
five tools, the library and `start.o` that `slopcc` made of itself had the bytes of the published package.

On 2026-12-31 came the round made with SDK 5 (D-288): sixteen programs, each from the tag in its own repository, most
of them with fixes from two tests of the whole system ([#631](https://github.com/Slopinux/slopinux/issues/631)). Their
recipes take the C library from the package `sloplibc`, whose 0.1.1 had come the evening before. An ordinary user in
QEMU installed the fifteen that have a recipe from `dev` and built them with `slopcc` 0.1.3. Every program had the bytes
that a `slopcc` without the library gives (D-261).

Then `slopcc` 0.2.0, whose package has only the programs: `sloplibc` brings the library (D-261). An ordinary user in
QEMU upgraded 0.1.3 to it, which installed `sloplibc` too, and went on with `cc`. They built it from its recipe, and the
five programs had the bytes of the published ones. `slopfetch`, `slophello` and `slopsh` from their recipes had the
expected bytes too. An old recipe that names `/deps/slopcc/lib` has to ask for `slopcc@<0.2.0` from now on.

On 2027-01-01 `sled` 0.1.0 (SLopinux EDitor, a nano-style console text editor, tag `v0.1.0` in
[Slopinux/sled](https://github.com/Slopinux/sled)) was published in `dev` and `extra`. In QEMU an ordinary user installed
and verified it from `dev`, edited and saved a file interactively on the console, and built `sled@0.1.0` from
its published recipe with `slopcc` 0.2.0 and `sloplibc` 0.1.1, then installed and ran the built editor.

`slopcc-bootstrap` is only for building `slopcc`, whose recipe names it. It has the same programs, so SPAM
refuses to install both in one profile. A program built with `cc`:

```sh
spam install slopcc
cc hello.c -o hello
```

## Contents of `core`

The packages of the base system, `slopcc` and `sloplibc` (targets version 13), signed with the publisher key `3a9dc2f8…` and
there only as binaries: the recipes follow (D-275). Twelve were published as 0.1.0 on 2026-12-26, each
made from the tag `NAME-v0.1.0` here, commit `9ef32c85`. On 2026-12-28 `slopsetup` and `slopinstall`
0.1.0 followed, and 0.1.1 of the nine components that had their first release from their own
repository. On 2026-12-29 came `spam` 0.2.0, `slopdisk` 0.1.0, `slopbox` 0.1.2, `slopuser` 0.1.1 and `slopbase`
0.1.0, then, after the change of the installer (D-284), `slopinstall` 0.2.0, `spam` 0.2.1 and `slopcc` 0.1.2, and at
last `slopbox` and `slopcc` 0.1.3. On 2026-12-31 the thirteen programs that were made with SDK 5 followed (D-288),
`sloplibc` 0.1.1, `slopcc` 0.2.0, which needs it (D-261), and `slopbase` 0.1.1. All but the twelve are the same archives as in `dev`.
`slopcc` and `sloplibc` are in no image; a user installs them.

| Package | Archive SHA-256 |
|---|---|
| `slopbase` 0.1.0 | `5816929faff785447bf67f1320b43d0228636ded0ef1c529ef34358519f1d976` |
| `slopbase` 0.1.1 | `2615453facd644b9659aa1bb546a7884483f04a6aa0ce998e87ba675cf45b5b3` |
| `slopbox` 0.1.0 | `c926d4d6e139143c05901181b5eb143910b46bd208d547591865cd86e2909d52` |
| `slopbox` 0.1.1 | `e9312032001bf26c49b349cbe4d8917c212d36957d0cf949360567b4484cac39` |
| `slopbox` 0.1.2 | `a2a75734fc301be50093cf2b47081f1b097412a1a5a5a31d967b512c488825cc` |
| `slopbox` 0.1.3 | `d914cdf979cec988a0a5b00737b151180cdd500e72d04e94a0412685b03cb635` |
| `slopbox` 0.1.4 | `091440a404b677e747c536811911bd2901405e7ce136a355f56433836c30f071` |
| `slopcc` 0.1.2 | `2e21d25085d675a0edbf16e39b9c2f609762bfedd2afc3dd930f9b5814627c27` |
| `slopcc` 0.1.3 | `cb4afd4e451f0474377e984ad0a7756545f4dc476c75aac6e09325481fb2a081` |
| `slopcc` 0.2.0 | `aa17716defe8f76d156a49df48993b49b17e8d9a8031028cbd8ba94ec2c5c78e` |
| `slopctl` 0.1.0 | `a72979ab3907b79d126ba2d97b7c2f67ef7e8b4def6e76474ebc035f158cf97c` |
| `slopctl` 0.1.1 | `631242e3e4eba9b2c19e8e6a9af40d2cedda96f714b123d73544840c6cacd8fd` |
| `slopctl` 0.1.2 | `2da34473ff779bd2027ea0ca18f9e1d0d1fc8c5de848cd567b789e41cde4db7e` |
| `slopdisk` 0.1.0 | `40ec72bd0c1e6ae6886b60fbaf9898d6fd820cf6d7cc2d308726dc32bad3afdd` |
| `slopdisk` 0.1.1 | `9b3e86a375f20669b1bddc4186757854ecce6cbfbe7e311591cf8d3c8245f2c5` |
| `slopgfx` 0.1.0 | `565a93bd8b695b9065ad4818ed35c7b55f05071450b11776436cbfa6f0a8d5b7` |
| `slopgfx` 0.1.1 | `54946871ec45c8027b32ae46f28e27ccc253f5d78c6f6911f05a9e5b460a4130` |
| `slopgfx` 0.1.2 | `d4914348b1b880cb70f3dc6dbf429c0a0acc8a89de9cff4a2bee252041c78234` |
| `slopinit` 0.1.0 | `b0d2671e2330029290f43c0300fce9c0a4a229d49aecb76985fa524bae7e04cc` |
| `slopinit` 0.1.1 | `3e42bf2d283559e5a83d23dbd642a89e5ab2dcc53ef2e453daabebe542da060f` |
| `slopinit` 0.1.2 | `0f0c0a13b2336bb76e25f79e27ab03e21cc95bf4cc7a5762c7aae8e2fa467c18` |
| `slopinstall` 0.1.0 | `e9948c219edd83d959b8a4458b53d8e3e0849b807c61b6aed9a51ca775905d4b` |
| `slopinstall` 0.2.0 | `9699b6817f8852455b006f4060ae8a7d4dbdd57d343594d34b9066f5b060f518` |
| `slopinstall` 0.2.1 | `d24e57a81d694d7a45665379de069c73332e15a90d3940eb405bc305262b9ea2` |
| `slopinstall` 0.3.0 | `24247efde579f7b0c4eba1f3eb5bad6b881ddc39e7a0a5abb07b0c1953efa7bd` |
| `sloplibc` 0.1.1 | `fd391ab8181f46c1c691490cd7ea49f5fd4938a3c728b364d06dd06cb63fbd27` |
| `sloplog` 0.1.0 | `7c863e27d536084b06d8ffa8e59a66c3905c8f256bf893b6df33887962bbc4f1` |
| `sloplog` 0.1.1 | `dbe03452ad3c80bad71e61209656b371a5767b57424b015de579444f504f13b3` |
| `sloplog` 0.1.2 | `7083cfc9e0c0fd764337982007d45d58c82a63ef5868248ac7594c643fef1d12` |
| `sloplogd` 0.1.0 | `c3de55d607290503369168a5a56707fba511c119f173f59f34c6043987a3f3a3` |
| `sloplogd` 0.1.1 | `4de4021751158856924b83ada6765325f6f36887f485e47fc38d8fa331c6fc56` |
| `sloplogd` 0.1.2 | `eaffc23675b831d57082022eba37a86fc09029f16ce3f7b583cbbf4b1ef5e41c` |
| `slopnet` 0.1.0 | `8aa65b2da728f94fbeb963faff0569b76fd8581604948242bf356d5df22a32a1` |
| `slopnet` 0.1.1 | `8c4dff241e4d26f474fb812e64b7491d05e3926b9595e09adfced684c937f62f` |
| `slopnet` 0.1.2 | `44e2533a56a2bec18beee94ed9f664816b8622510c5ea4c90007acc6af7f2200` |
| `slopsetup` 0.1.0 | `9bb430093cf2b035c74d50d4369e1b2e1416393361d91c04dbde7187fc5f9f8e` |
| `slopsetup` 0.1.1 | `dc4eb758df60c8094d96784e7a264dac35feb1cec8f6755c0afe5fe93a795bd4` |
| `slopsh` 0.1.0 | `4c9f3291350f1b0205ed009d449f69ecfa55601e1c8b674c28a7722df6a58942` |
| `slopsh` 0.1.1 | `30378849ca615a72522a8c8d52a1ebbdb49533df6ea4a748d7700daef29f3f42` |
| `slopsh` 0.1.2 | `c0ed5528a1e40173acf8f252a2a4d7ac6a0cb7b710160e6e02ed5c7df1009cf2` |
| `slopuser` 0.1.0 | `9dfbfdf90ebf5a779ff28fcb8667cb308034e40d2040a6a3d10bc49cc4b232e8` |
| `slopuser` 0.1.1 | `8b6af7c017798ec0372ade252cca485f6c1434dfba9bcebd6775ff733e9231f7` |
| `slopuser` 0.1.2 | `b103c84a7d2b8c3f30a582fa777d4ad92c8b77b5980dcd871cbc070f4bf65c9c` |
| `spam` 0.1.0 | `b89f2b06b35a85c79ef2ca7002b9998d82cb9692bfd2feb88863c5382bc30339` |
| `spam` 0.1.1 | `8a5e5a4534fdaf43da64fdd5776fc203e2b605114cb9e40cbfcc8b60904f476b` |
| `spam` 0.2.0 | `6c1927cc1e02f8cb67e040f9a769f7368af0dd1e1f5f9ace45b948350352e090` |
| `spam` 0.2.1 | `a34ffea8b0d228967f1e023122134aae24d3e42fbba77aa00ee6cac3f069d831` |
| `spam` 0.2.2 | `868d8afc311f366b1f71fabe73915c87ebbe874c6660cde0df62ac225e1917dc` |
| `spam` 0.3.0 | `49e6ed0ca1be0726437e8ec90d49591da0611356a7f230069472e5af801233df` |

`stage10-firstboot` and `stage10-install` 0.1.0, the old names of `slopsetup` and `slopinstall` (D-279), were there
too. The owners removed them on 2026-12-28 with `spam repo unpublish`, because nothing uses them. The signed list
names the reason, and these two versions can never be published again. Their records stay in
`packages/released.txt`.

All twelve were installed and verified from there with a `spam` client on the same day. As a
trial, the disk, the installer and the Live image were built from them with Arch's kernel, and they
passed their boot tests. This was repeated on 2026-12-28 with `slopsetup` and `slopinstall`, and again with the
nine packages 0.1.1, with the same result. A user in QEMU who had 0.1.0 of the nine from `core` got 0.1.1 of
all with `spam upgrade`. On 2026-12-29, with the five new ones, the images passed once more, a user upgraded
`slopbox`, `slopuser` and `spam`, and `spam bootstrap` filled an empty directory with `slopbase` and its ten packages. Later that day the images of the new
installer (D-284) were built from a copy of `core` with the last versions, passed their boot tests and installed a
system. From `core` itself a user upgraded `spam` and `slopinstall`, and a program that its `slopcc` had built ran.
On 2026-12-31 an installed system in QEMU took all ten new programs from `core` with `spam upgrade` and started again with
them. With the same packages from a local repository, `spam rollback` led back to the old ones, which also started.

```sh
spam repo add core https://spam.piwo.ovh/core --root-sha256 648d15558cb0952f1e836af87016b7a8ec06dd34172dea227b67190c5866804f --ca ~/gts-root-r4.pem
spam update
```

## Contents of `extra`

Programs that are no part of the base system (targets version 5). They are the same archives as in `dev`, each also
as a recipe. To build from a recipe a user also needs `core`, for `slopcc` (D-268). In QEMU a user with both channels
upgraded `slopfetch` 0.1.4 and built 0.1.5 from its recipe.

| Package | Archive SHA-256 |
|---|---|
| `sled` 0.1.0 | `ce9da8c1a6bda0dcafb550c8485e36c8d27491b27efb5f0b15287d0002eeb4f7` |
| `slopfetch` 0.1.4 | `37d39032aa904fcdacad04169b2aa3c11bf7f06a95132d52a0dc210020644422` |
| `slopfetch` 0.1.5 | `09580b8c221469b72d92643a44434d1e3a92a1fbdbfc5d37b00525035ae915d1` |
| `slopfetch` 0.1.6 | `c58cd2276ca343e554320c76497e765e7aefbd67b3c7a2240f4cd4ea92ae68aa` |

```sh
spam repo add extra https://spam.piwo.ovh/extra --root-sha256 2890c3ee4bcd0830d4154e4917bc784cab94d57a01de76273f655edf9c2d219d --ca ~/gts-root-r4.pem
spam update
spam install slopfetch
```

## Keys and signatures

All four channels work the same way:

- `root` and `targets` each list two keys, one per owner, and need one signature. The
  private keys stay with the owners. Agents hold no keys and publish nothing.
- `snapshot` and `timestamp` have one key each, on the server. It signs them for a release
  it has checked, and renews them by itself: 30 days for `snapshot`, 7 for `timestamp`.
- Renewal does not extend `targets`. In `dev` and `core` it expires on 2027-12-28,
  unless an owner signs again before then.
- The fingerprint a client gives to `repo add` is that of root version 1 and stays valid:
  clients follow the signed chain to the current root.

## Publishing

The tools are in [spam-tools](https://github.com/Slopinux/spam-tools), whose README has the
commands. An owner:

0. for a package made in this repository, sets its tag `NAME-vX.Y.Z` and checks it
   ([the commands](../DECENTRALIZATION.md#the-tag-of-a-package-made-here));
1. fetches and verifies the channel's current metadata into a new directory;
2. signs the package with a package key (`spam package`), or checks one already signed;
3. signs the new `targets` metadata with `admin.py publish`, which writes one JSON file and
   uploads nothing;
4. sends that file with `publisher.py send`.

The server refuses a release that is not based on the channel's current metadata, so an old
copy has to be fetched and signed again. Never reuse a published version number, including
one that was withdrawn.

A package must not have a command of the images' `/bin` in its `bin/`, unless the command is
its own, and `passwd` is in `bin/` of no package (D-243). `scripts/release.py` refuses to
write such a package. `spam package` does not check it, so look at a tree made in another way
yourself.

For a component with its own repository, step 2 starts from a directory that
`scripts/release.py prepare` wrote (D-241): `tree/` for the package, `recipe/` for the
recipe, and `SHA256SUMS`. Check it, then sign both with the same key:

```sh
python3 release.py try release build/bin/spam
spam package release/tree --sign-key KEY --output OUT
spam package release/recipe --recipe --sign-key KEY --output OUT
```

`try` compares the files with `SHA256SUMS` and makes a trial release with keys of its own;
it never reads `KEY`. Copy the directory as a tar archive, because the mode of the programs
is part of the package. A library's directory also has `NAME-VERSION.tar.gz`, its source, which
an owner adds to the tag's release page on GitHub (D-254, D-261). A directory with a file
`TEST-ONLY` is never published here (D-265).

`slophello` 1.0.0 and 1.0.1 were signed by GitHub Actions in
[their own repository](https://github.com/Slopinux/slophello), with a key of their own. From 1.0.2 on an owner signs
its releases like all others.

A release of `slopcc`, from the tag `vX.Y.Z` in its own repository, has such a directory for each of its
two packages, `release/slopcc` and `release/slopcc-bootstrap`; the second has no `recipe/` (D-255). Sign
both for the same publication, unless the version of `slopcc-bootstrap` is in the channel already. A
package signed this way has the same files as one made by `spam build`, but is not marked as built
locally (`[local-build]`, D-133).

For the programs of the base system, `make packages` writes one tree for each package of
`packages/base.toml` to `build/packages/` (D-245), without recipes. ZBager signs
them for `core` (D-275). On the commit to publish, with `make check` passing and the version in
`packages/base.toml` never published before, the tag is set and checked first, for example
`slopnet-v0.1.0`. `spam` is written in Rust, and another version of `rustc` makes another program.
Build it with the version that CI uses, so that it is the program in the SDK of that commit, which
CI tested. Then, on the commit of the tag:

```sh
git switch --detach slopnet-v0.1.0
make packages
(cd build/packages && sha256sum -c SHA256SUMS)
spam package build/packages/slopnet --sign-key KEY --output OUT
```

Then continue with step 3. The images can be locked to the published packages
([DECENTRALIZATION.md](../DECENTRALIZATION.md#the-first-released-images)). `slopfetch` is not one
of them (D-268): its package comes from its own repository.

## Historical `main` repository (retired)

The following record describes the old test setup. Its commands, fingerprints,
package inventory and publication plans do not apply to the live channels.

`https://spam.piwo.ovh` served a signed SPAM repository named `main`. This was
test infrastructure, not a production trust root: the keys were generated for
this repository and Slopinux crypto has had no independent review (AGENTS.md §8a).

## Contents

| Field | Value |
|---|---|
| URL | `https://spam.piwo.ovh/` |
| Repository name | `main` |
| Root metadata SHA-256 (the client's `--root-sha256`) | `3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb` |
| Root version / expiry | 1 / 2036-12-31T00:00:00Z |
| Targets, snapshot and timestamp | versions 5 / 5 / 5, expiring 2027-12-31T00:00:00Z |
| Package | `slopfetch` 0.1.0, 0.1.1 and 0.1.2 (`x86_64`); see [the package record](https://github.com/Slopinux/slopfetch/blob/main/docs/slopfetch/README.md#historical-package-on-main) |
| Package | `hello` 1.0.0, `x86_64`, archive SHA-256 `a4cddee0639158e197ee3acdd82a96d12e33d2b5d769cd2c2f2180e642821d74` (3,785 bytes) |
| Publisher key of the package | `0f5774b8f1681d6d159da3e6de670c0951eea39095155a37d3bf7b2461adf410` |
| TLS certificate | `piwo.ovh` leaf through Google Trust Services `WE1` to `GTS Root R4`; the anchor is the system's `GTS_Root_R4.pem` (SHA-256 `7e8b80d078d3dd77d3ed2108dd2b33412c12d7d72cb0965741c70708691776a2`). On some systems `/etc/ssl/certs/GTS_Root_R4.pem` is a symbolic link, which SPAM refuses: copy it to a regular file with `cp -L` and pass that copy |
| Private keys | Kept outside the repository in a 0700 directory (role keys and package key files); never uploaded or committed |

No offline backup of the private keys has been made; the key directory is the only copy.

The `hello` payload is `build/bin/slophello` (it prints `Slopinux slophello: boot ok`).

## Installing from it

As an ordinary user (the user scope):

```sh
# SPAM refuses the symlink in /etc/ssl/certs; take a regular copy first.
# A Slopinux image without ca-certificates needs the same PEM from a trusted
# host; check its SHA-256 against the table above before using it.
cp -L /etc/ssl/certs/GTS_Root_R4.pem ~/gts-root-r4.pem
chmod 0444 ~/gts-root-r4.pem
spam repo add main https://spam.piwo.ovh \
    --root-sha256 3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb \
    --ca ~/gts-root-r4.pem
spam update
spam install hello
hello
```

In the system scope, run the same commands in a root shell (not through `sudo`
with the user's `~/gts-root-r4.pem`, which is owned by the user and refused).
Copy the CA anchor to a root-owned path first, then put `--system` before each
command:

```sh
cp -L /etc/ssl/certs/GTS_Root_R4.pem /root/gts-root-r4.pem
chmod 0444 /root/gts-root-r4.pem
spam --system repo add main https://spam.piwo.ovh \
    --root-sha256 3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb \
    --ca /root/gts-root-r4.pem
spam --system update
spam --system install hello
```

The installed program is at
`/var/lib/spam/profiles/default/current/tree/bin/hello`; the login `PATH` of
every account includes that directory (D-093).

The `--ca` file is required because `https://` repositories name their trust
anchor explicitly (D-120); it must be a regular file, not a symbolic link, and
the repository's own Ed25519 metadata and package signature are independent of
the TLS certificate.

## How this repository was made

The role keys and the package key were generated once, then the repository was
created and published with the real publisher commands:

```sh
spam key generate KEYS/root
spam key generate KEYS/timestamp
spam key generate KEYS/snapshot
spam key generate KEYS/targets
spam key generate KEYS/packages
spam package TREE --sign-key KEYS/packages --output OUT
spam repo create REPO --name main \
    --role-key root=KEYS/root.pub --role-key timestamp=KEYS/timestamp.pub \
    --role-key snapshot=KEYS/snapshot.pub --role-key targets=KEYS/targets.pub \
    --expires root=2036-12-31T00:00:00Z --expires targets=2027-12-31T00:00:00Z \
    --expires snapshot=2027-12-31T00:00:00Z --expires timestamp=2027-12-31T00:00:00Z \
    --signing-key KEYS/root --signing-key KEYS/timestamp \
    --signing-key KEYS/snapshot --signing-key KEYS/targets
spam repo publish REPO OUT/hello-1.0.0-x86_64.slpkg --root-sha256 ROOT \
    --publisher-key KEYS/packages.pub \
    --expires targets=2027-12-31T00:00:00Z --expires snapshot=2027-12-31T00:00:00Z \
    --expires timestamp=2027-12-31T00:00:00Z \
    --signing-key KEYS/targets --signing-key KEYS/snapshot --signing-key KEYS/timestamp
```

`KEYS`, `REPO`, `TREE` and `OUT` are paths chosen by the publisher; `ROOT` is
the root metadata SHA-256 printed by `spam repo create` (the client's
`--root-sha256` in the table above).

`TREE/package.toml` is the package metadata (`hello`, 1.0.0, x86_64, MIT) and
`TREE/payload/bin/hello` is `build/bin/slophello`. The upload uses an explicit
allowlist: only versioned metadata and package archives first, then
`repository.json` last through a temporary file and a rename. Legacy `.lock`
files, private keys, build files and symbolic links are not
uploaded. For example, with Bash, set `REPO` to the publisher's staging tree
and `PUBLIC` to an absolute path on the mounted destination. Use a trusted,
exclusive destination. For a remote transport replace the receiving `tar`
and the final copy and rename with their remote equivalents.

```bash
set -eo pipefail
: "${REPO:?}" "${PUBLIC:?}"
cd -- "$REPO"
files=(metadata/root/*.json metadata/snapshot/*.json metadata/targets/*.json packages/*.slpkg)
for file in "${files[@]}" repository.json; do
    [[ -f "$file" && ! -L "$file" ]] || exit 1
done
tar -cf - "${files[@]}" | tar -C "$PUBLIC" -xf -
cp repository.json "$PUBLIC/.repository.json.new"
mv "$PUBLIC/.repository.json.new" "$PUBLIC/repository.json"
```

## Updating and renewing

Keep using the same role keys and the same root; hand out the one
`--root-sha256` above. Download or keep a local copy of `REPO`, publish new
archives with `spam repo publish`, renew expiring roles with
`spam repo sign` (targets also needs snapshot and timestamp dates), and upload
the changed public files again with the allowlisted upload above: new versioned
files first, then `repository.json` through the temporary file and rename.
Verify the served SHA-256 values against the local files afterwards and delete
stale files explicitly when unpublishing. Do not upload the private keys: they
are only read by the publisher. The metadata must be renewed before
2027-12-31T00:00:00Z or clients will refuse it; the root stays valid until 2036.
The TLS anchor is pinned to GTS Root R4: if the certificate is reissued by
another CA, update the `--ca` file and the one in the installer
(`config/slop/installed/gts-root-r4.pem`, D-291), and tell clients to run `spam repo set-ca main
NEW-CA.pem`; the repository's own Ed25519 trust is unchanged. The current
certificate expires 2027-02-20; renewing it is outside the repository's control.

## Verified install

On 2026-12-13 a local check ran the user-scope commands above in a scratch state:
`repo add`, `update`, `install hello`, running the installed binary and
`spam check` all passed. A QEMU Slopinux image built for this check (slopinit,
slopnet, a virtio network card and `spam`) fetched the repository over the live
HTTPS URL with QEMU user networking, added it in the system scope, installed
`hello`, ran `/var/lib/spam/profiles/default/current/tree/bin/hello` as root,
then ran the same binary as `alice`; `scripts/run-qemu.sh test` reported
`PASS` (banner `spam-live-repo: alice: PASS`, clean poweroff, no kernel panic)
in 62 s under KVM; the same image rebuilt with the final key-file fixes passed
again in 63 s. The QEMU image and its build script were ad hoc and are not
committed, so this check cannot be rebuilt from the tree alone. The QEMU build
and log are under `build/test/spam-install-image` and `build/spam-live-repo`
(not committed).

## Security model

- The server holds only public repository files. The private role and package
  keys are kept by the publisher only, never uploaded and never in git.
- Clients verify the Ed25519 root, targets and package signatures and apply the
  repository rollback rules (D-091). A compromised server can deny service or
  serve stale or undeleted bytes, but cannot forge a package without the private
  keys. TLS protects transport privacy and authenticity only; it is not the
  package trust anchor.
- The repository is test infrastructure. Its keys were generated for this test,
  Slopinux crypto has had no independent review, and the repository must not be
  used as a production trust root. Back the key directory up offline: losing it
  means clients must add a new root fingerprint instead of renewing in place.
- Use a publisher-owned `REPO` (0755) and stop all file-lock publishers
  before switching to directory locks. The key directory is mode 0700
  and no raw seed copy is kept.

## Key compromise and rotation

- **Server compromise:** the private keys are not on the server. Restore the
  public files from a known-good local copy, verify the root and package hashes,
  and treat the served bytes as untrusted until then. Clients' signatures and
  rollback rules still apply.
- **Package key compromised:** generate a new package key
  (`spam key generate KEYS/packages2`), publish new archives with
  `--publisher-key KEYS/packages2.pub`, and unpublish or replace the archives
  that must no longer be offered. Existing versions stay verifiable with the old
  public key recorded in their targets entry.
- **Role key compromised:** use `spam repo rotate-key` with the root key,
  `--expires root=DATE` and the replacement role key. With the required keys
  and expiry dates it re-signs the role and referencing metadata, so a separate
  `repo sign` is normally unnecessary. Clients follow the trusted root chain.
- **Root key compromised or lost:** with the single root key of this test repository
  there is no threshold recovery. A compromise needs a new root and a new
  fingerprint given to clients out of band; a lost root key cannot be recovered.
  This is one reason the repository is test infrastructure, not a production
  trust root.

## Package signing key format (fixed by D-146)

When this repository was first published, `spam key generate` wrote the 97-byte
role-key file (`slopinux-ed25519-private-key-v1\n` plus 64 hex digits and LF),
while `spam package --sign-key` and `spam build --sign-key` read only a raw
32-byte Ed25519 seed or 64 lowercase hex digits. The first package therefore
used a seed extracted from the generated key file; that raw copy was removed
after D-146 because the key file rebuilds the same archive.

D-146 makes `--sign-key` accept the 97-byte key file directly, so new packages
use `KEYS/packages` and no conversion:

```sh
spam package TREE --sign-key KEYS/packages --output OUT
```

The existing `hello` archive keeps the same publisher key and signature format.
The real `spam package` with `KEYS/packages` rebuilt that archive
byte-identically (SHA-256 `a4cddee0…821d74`), so the key file alone reproduces
the published package and no raw seed copy is kept.
