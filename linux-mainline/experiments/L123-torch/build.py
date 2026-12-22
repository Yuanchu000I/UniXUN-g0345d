#!/usr/bin/env python3
"""Create a compact, RAM-only UFS or watchdog trial from the tested L028/L029 recipes.

Build in a new WSL cache. Keep the old experiments and their pins immutable.
"""
from pathlib import Path
import argparse, hashlib, json, os, shutil, subprocess, sys, tempfile, zlib
from wide import render_wide
from compact32 import build, require, sha

root = Path(__file__).resolve().parents[2]
exp = root/'experiments'
ufs = exp/'ufs-ro-prep'
wdt = exp/'wdt-prep'


def run(*cmd, **kwargs):
    return subprocess.run(cmd, check=True, **kwargs)


def replace(text, old, new):
    require(old in text, 'recipe changed: '+old)
    return text.replace(old,new)


def prepare(profile, workspace, num):
    storage = profile.startswith('ufs') or profile in ('input1', 'pmic1', 'root1', 'smp1', 'power1', 'battery1', 'float1', 'bl1', 'bl2', 'gpu1', 'gpu2', 'gpu3', 'kms1', 'kms2', 'kms3', 'kms4', 'kms5', 'kms6', 'kms7', 'kms8', 'kms9', 'kms10', 'kms11', 'kms12', 'kms13', 'kms14', 'kms15', 'kms16', 'kms17', 'kms18', 'kms19', 'kms20', 'kms21', 'kms22', 'cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3','mob1','data1','pwm1','hs1','hs3','wake1','wake2','idle11','idle10','idle9','idle8','idle7','idle6','idle5','idle4','idle3','idle2','idle1','wifi13','wifi12','wifi11','wifi10','wifi9','wifi8','wifi7','wifi6','wifi5','wifi4','wifi3','wifi2','wifi1','net2','net1','kms24','kms23')
    locked=profile in ('p1','p2','p3','p4','p5','p6','p7','p8')
    smp=profile in ('cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3','mob1','data1','pwm1','hs1','hs3','wake1','wake2','idle11','idle10','idle9','idle8','idle7','idle6','idle5','idle4','idle3','idle2','idle1','wifi13','wifi12','wifi11','wifi10','wifi9','wifi8','wifi7','wifi6','wifi5','wifi4','wifi3','wifi2','wifi1','net2','net1','kms24','kms23','kms22','kms21','kms20','kms19','kms18','kms17','kms16','kms15','kms14','kms13','kms12','kms11','kms10','kms9','kms8','kms7','kms6','kms5','kms4','kms3','kms2','kms1','gpu3','gpu2','gpu1','bl2','bl1','float1','battery1','power1','smp1','smp','p2','p3','p4','p5','p6','p7','p8')
    label = 'L029' if profile=='wdt' else 'L028'
    tag = label.lower()
    base = exp/(label+'-probe')
    version = '7.3.8-g0345d-'+('ufs-ro'+profile[3:] if storage else 'wdt1')
    if storage:
        k = r = ufs
        pins = {'Image':'2e6f8715664c52769cccd0001a3a13f2652f1bfd2672aab623be363ffec5dc41',
                'ufs-ro.dtb':'b9b0ec5314c09ab6e7d5c246b6ac8ae93962921f2479d7c783f0276bca00d5ad',
                'kernel.config':'7e090c78a1746484cffbd7c00d51d06043ec9c38b518b20ecdc4f9365a1736a3'}
        if profile=='ufs2':
            k=exp/'ufs-ro-fix'
            pins.update({'Image':'bfcc28492749fd85ea1704cb83e8651293e42f03ce1130b1fa86367c9eeeebff',
                         'kernel.config':'c07d029f3fcacb6be3236b6b0a1098061556f0c1b9b4a3298c83191c1805a6e7'})
        if profile=='ufs3':
            k=exp/'ufs-ro-next'
            pins.update({'Image':'b978544a2e0d0e3b81e109f89eed7bf536acd3ca9b85a9b6271e40ebe89f76b4',
                         'kernel.config':'61ff166f1af70b9755082f91a4a21f73a410a13628cad0730ac40ce3238491d4'})
        if profile=='ufs4':
            k=exp/'ufs-ro4'
            pins={'Image':'704964de1822dc95f1e4f3c17a3aceacbcfe5b8ca160a81d6eae42bde24758a2',
                  'kernel.config':'9e634339fdf24df98419ab000368c52c1bc1612b5793d8bebdf6392d2c3dc1b4',
                  'ufs-ro4.dtb':'5f3e31723948b9eb15892fde80c391dfbe3fe513080676392b2be80c1cfbaa86'}
        if profile=='ufs5':
            k=exp/'ufs-ro5'
            pins={'Image':'b0f8407a37ea3cd99ea0301e7ffec504ed272ed8f1c24bf95fb9d05e7c488135',
                  'kernel.config':'217fc6a4fd2ade77aae660e9167ddb784a006f8a1e7a9c0710204f7d1742e1c1',
                  'ufs-ro4.dtb':'5f3e31723948b9eb15892fde80c391dfbe3fe513080676392b2be80c1cfbaa86'}
        if profile=='ufs6':
            k=exp/'ufs-ro6'
            pins={'Image':'26a9045984ea2eeb2f0af14d6aa250209accdfa9e6f99d64562fb27d94d9d210',
                  'kernel.config':'296d627c8b697c73c1be62932692684d7f4a562efde14f987cd5112ffee6f3a8',
                  'ufs-ro4.dtb':'5f3e31723948b9eb15892fde80c391dfbe3fe513080676392b2be80c1cfbaa86'}
        if profile=='ufs7':
            k=exp/'ufs-ro7'
            pins={'Image':'2470ac2bd74273c041aa899764d3707b34cfbf21e8845b23c20370be66d95469',
                  'kernel.config':'565bec611f8642cffe37c94e596bc6776a0124949dcb729c696ddd88134af0a7',
                  'ufs-ro4.dtb':'5f3e31723948b9eb15892fde80c391dfbe3fe513080676392b2be80c1cfbaa86'}
        if profile=='ufs8':
            k=exp/'ufs-ro8'
            pins={'Image':'e1f137ce9df792e651c6caf1a6486a357cd3d43f46e17dd84ca9abe817d00cf1',
                  'kernel.config':'d79c6d4f4b2bf3ee87a4e5aec9c8abe9dcc91523676db1ccb3504da733af5c92',
                  'ufs-ro4.dtb':'5f3e31723948b9eb15892fde80c391dfbe3fe513080676392b2be80c1cfbaa86'}
        if profile=='ufs9':
            k=exp/'ufs-ro9'
            pins={'Image':'ed7cbc0f711815882bf12bbcc394449b47dcb06acfcbed07d38a8bec26b91df6',
                  'kernel.config':'a31b501d4f283e6430761975a1f91cf10dddce86a879dbd0e95663608a341d53',
                  'ufs-ro4.dtb':'5f3e31723948b9eb15892fde80c391dfbe3fe513080676392b2be80c1cfbaa86'}
        if profile=='ufs10':
            version='7.3.8-g0345d-ufs-ro9'
            k=exp/'ufs-ro9'
            pins={'Image':'ed7cbc0f711815882bf12bbcc394449b47dcb06acfcbed07d38a8bec26b91df6',
                  'kernel.config':'a31b501d4f283e6430761975a1f91cf10dddce86a879dbd0e95663608a341d53',
                  'ufs-ro10.dtb':'a9ea10e058557d0be189f50bff68e948b9083d01f7f58e3803739243a082504a'}
        if profile=='ufs11':
            version='7.3.8-g0345d-ufs-ro11'
            k=exp/'ufs-ro11'
            pins={'Image':'1844236139c551847476413a50cc225e0e1aa6238415334d8f41c6f705c0fe46',
                  'kernel.config':'ca135eb56bc264bf4db4aa6bb8b620feab6e62ace21122306588d84831279094',
                  'ufs-ro10.dtb':'a9ea10e058557d0be189f50bff68e948b9083d01f7f58e3803739243a082504a'}
        if profile=='input1':
            version='7.3.8-g0345d-input-ro1'
            k=exp/'input-ro1'
            pins={'Image':'059a060f2cfdeb2a35ca9fe1d71afc24c21ea6818c7f24b65dbffb82b5a2d543',
                  'kernel.config':'335790fe3247daa30b7ba2c1c29e246371a6c7b2006f96fae84be843ef65d237',
                  'input-ro1.dtb':'4abbbb5553420ff68be04f1d5e73e1f339b877621628d59a920dfb3c4db7fd33'}
        if profile=='pmic1':
            version='7.3.8-g0345d-pmic-ro1'
            k=exp/'pmic-ro1'
            pins={'Image':'060e93664d1aab1bbb01dff73dfc58aa5baa005bdeb14bd77e8e029476b5524b',
                  'kernel.config':'317bce8cb672f19a843bc7e333a909df0871c47bc855099dad028775bf54ad23',
                  'pmic-ro1.dtb':'63c3e17b233b62d311d583d3929272fef16a9695aae0023dd07f22171b14c69e'}
        if profile=='root1':
            version='7.3.8-g0345d-root-ro1'
            k=exp/'L055-root-ro1'
            pins={'Image':'3f2ab7e8ec7df8c8bb7e8658ef248ac95babc31e9c8b035e3f01d688ea3c1d2a',
                  'kernel.config':'1bed19ea470c372e5ede938a09bf30ad34d311e866b9474afe397000ec604305',
                  'pmic-ro1.dtb':'63c3e17b233b62d311d583d3929272fef16a9695aae0023dd07f22171b14c69e'}
        if profile=='smp1':
            k=exp/'smp-ro1-prep'
            version='7.3.8-g0345d-smp-ro1'
            pins={'Image': 'a8f9ae9b7fc77214d4f7eb8600182ce30531083cceb99de84cc350a9ada939c6', 'kernel.config': '5482a8a17bd3e6d2a74ce4fed2ce68a1e9d23ee65e39992eb0bf7289bc7bc696', 'smp-ro1.dtb': 'c4c0e01b8c9fc3b60523651f6e3e940a9d25a469f693e7cee9e4b982b29815b7'}
        if profile=='power1':
            k=exp/'power-ro1-prep'
            version='7.3.8-g0345d-power-ro1'
            pins={'Image': '52dd0790bb812c87d2ff32d0140142b87c77e0d821bcac20adbb8b727ce50491', 'kernel.config': '63051339df46856bb4a9027dfcf2ae04df388fb14a89335b65d4373762319a5d', 'power-ro1.dtb': '6fc40fa8574ca41baceff70209813f5c3c98af50e258100add0055e9488a1aa8'}
        if profile=='battery1':
            k=exp/'battery-ro1-prep'
            version='7.3.8-g0345d-battery-ro1'
            pins={'Image': 'e45d1f47de2e3d76fe8570b8d331195a73091c3375a612736f28d609597953e2', 'kernel.config': 'bc27bd817ceb083909a0d6a0f5d8bc65a54b99e773e3a1d44da9f8441fd56d38', 'battery-ro1.dtb': '6fc40fa8574ca41baceff70209813f5c3c98af50e258100add0055e9488a1aa8'}
        if profile=='float1':
            k=exp/'float-ro1-prep'
            version='7.3.8-g0345d-float-ro1'
            pins={'Image': '75d3609f40d52cffd3b2ec757916673bc3fce3e765ca3dde83462e7b4937e6d7', 'kernel.config': '4a561fc356c6a6b96e787e66097bdb545a97d35fe4ba059611c1761049828567', 'float-ro1.dtb': '6fc40fa8574ca41baceff70209813f5c3c98af50e258100add0055e9488a1aa8'}
        if profile=='bl1':
            k=exp/'bl1-prep'
            version='7.3.8-g0345d-bl1'
            pins={'Image': '6954685db4c757c81df102cbaa8e928d718ba9212f2049c58e0e232e9abda67e', 'kernel.config': '998ac764a5dd954e6707409ca35b6595f43ebbef11ffa324134c58eb3e3dc9fc', 'bl1.dtb': '07677139939976b7413de095cbedf2d33128df1ba77c4fc9bb37040ffa698487'}
        if profile=='bl2':
            k=exp/'bl2-prep'
            version='7.3.8-g0345d-bl2'
            pins={'Image': '76f8468439db9c7f286977ee96a154da356003885d41cd9c81198bfbe5f6577b', 'kernel.config': 'dff260d9910213d2d91ad56ac6c0224f378576802c2936aff3ea68034dd9d08c', 'bl2.dtb': '07677139939976b7413de095cbedf2d33128df1ba77c4fc9bb37040ffa698487'}
        if profile=='gpu1':
            k=exp/'L066-gpu'
            version='7.3.8-g0345d-gpu1'
            pins={'Image': '030913ba20b3fda9d1735f7d02c2fbd03afd1ff29ba775385ccc072c1e4a887e', 'kernel.config': '6455ceb0a24f97a52ccb7895de312b73a6d0109b228b54f6359abd07db6acdae', 'gpu1.dtb': '58959047dd847093dc3f10e0ffa293d4a8565ee087d37cb1863a031265a79b33'}
        if profile=='gpu2':
            k=exp/'L066-gpu2-prep'
            version='7.3.8-g0345d-gpu2'
            pins={'Image': '6de67b423f7c7ff4237df4fdd24dd1de4b0272d7ca04d003be70a186ed55612f', 'kernel.config': 'd224809d438e252458679290ffcc997c6d24279ce76dd8ebce326a0976a9e709', 'gpu2.dtb': '58959047dd847093dc3f10e0ffa293d4a8565ee087d37cb1863a031265a79b33'}
        if profile=='gpu3':
            k=exp/'L067-prep'
            version='7.3.8-g0345d-gpu3'
            pins={'Image': '2af922f828d8844bb69244f695b4e6f3a955c2b41eaf8756211ce92df0385e47', 'kernel.config': '6ac304f92d911911d0382973a889c2824da4368007a70ffab60682d059140f5a', 'gpu3.dtb': 'f64624339f033eeff9000bd04e282cad281f2da3fd5f04be89ae017167120803'}
        if profile=='kms1':
            k=exp/'L069-prep'
            version='7.3.8-g0345d-kms1'
            pins={'Image': '8f94e804a6095b7545a23e7301f7552f4f79be0d555dff444da47bc001f34853', 'kernel.config': 'a388d735a48d983b1006b6d886fc5608ea7c213546c1c14ee4ac9b7778a4aa12', 'kms1.dtb': 'a01bc16eb7c65932f9c791c6b0c04714dea9c303653175f0aae9ca04f059a996'}
        if profile=='kms2':
            k=exp/'L069-prep'
            version='7.3.8-g0345d-kms1'
            pins={'Image': '8f94e804a6095b7545a23e7301f7552f4f79be0d555dff444da47bc001f34853', 'kernel.config': 'a388d735a48d983b1006b6d886fc5608ea7c213546c1c14ee4ac9b7778a4aa12', 'kms2.dtb': 'f2eb275d4fd87edc3d3f4a7aa61450e5482c4ac4fbdc697a795bad9d204eb8f5'}
        if profile=='kms3':
            k=exp/'L069-ro'
            version='7.3.8-g0345d-kms3'
            pins={'Image': 'd37a9349e3134ec7a9f901e9c3acad434cadce129a3d272375e9bfb8b4a03ab8', 'kernel.config': '258044deb5a29286e62ed76ab534c432e464d985bf6239ad4070d06e0b1e9fe7', 'kms3.dtb': 'f2eb275d4fd87edc3d3f4a7aa61450e5482c4ac4fbdc697a795bad9d204eb8f5'}
        if profile=='kms4':
            k=exp/'L069-safe'
            version='7.3.8-g0345d-kms4'
            pins={'Image': '87d8c8c5fa853bb3b60141c8c25430ecd03c272422928feb2a2ffbf3be505705', 'kernel.config': 'e37952394e0ecc5303989076f5fe0c2838c46f47554bbe5ee6d52b4dcc66d78d', 'kms4.dtb': 'f2eb275d4fd87edc3d3f4a7aa61450e5482c4ac4fbdc697a795bad9d204eb8f5'}
        if profile=='kms5':
            k=exp/'L069-clocks'
            version='7.3.8-g0345d-kms5'
            pins={'Image': '4dc0c02a9e3da27352917abdb326d4f001c6a1e6159da0a15d776f84c554bb20', 'kernel.config': '7bb25478ac18c6b221cfe12c8c36a7ec3fe598b3c747e8a35e7250d20e5e957f', 'kms5.dtb': 'f2eb275d4fd87edc3d3f4a7aa61450e5482c4ac4fbdc697a795bad9d204eb8f5'}
        if profile=='kms6':
            k=exp/'L069-domain'
            version='7.3.8-g0345d-kms6'
            pins={'Image': 'cd12666f731cc6063f8a4aed1596fb6366485f7436b4329a0b70b37be8079983', 'kernel.config': '36cbd14f9a5fa81670cfa2bdbcb8fda40bf115ef8612c071178b286b26e857e4', 'kms6.dtb': '328fae3652c0f40e9230963cf47e40b942668ee2833eba4fde31646848e941fb'}
        if profile=='net2':
            k=exp/'L074-net-power/net2'
            version='7.3.8-g0345d-net2'
            pins={'Image': 'cbe0a263ca239bb6e50af07fbb25d709b089074db0424f8dbf939ddf6e489bd3', 'kernel.config': '89bbfbb24d6d4fd04b1a550e28565c13c5e86d99e0c823541fa4a6c81dc31a51', 'net2.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='net1':
            k=exp/'L074-net-power'
            version='7.3.8-g0345d-net1'
            pins={'Image': '119389adab2abfe4a2d795b62075104adda0382313bd32e7f6cbe651828248bc', 'kernel.config': 'ebfb8e636e06142039a95be59c87e8e7f19a8d0c0ce4e6d377bea3300e758de6', 'net1.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='cold2':
            k=exp/'L081-persist'
            version='7.3.8-g0345d-mob1'
            pins={'Image': '1bbcfcaa61e18e19d164687a4ab84ca0f0787452b1aaebc42c58ec0deeb5e25a', 'kernel.config': '3d78ddbef323d009a8ee7c769b679b3a34d709e6a926d6d5de5d9bdab51cace3', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='auto1':
            k=exp/'L082-auto'
            version='7.3.8-g0345d-auto1'
            pins={'Image': '2247d195456d615d0b9d8a2727fda0ebc6b0e18ff322a7f319bca0cf4b509d75', 'kernel.config': '55eabad9ad107247315b940b6fdd11a863ef616ba99253f6295b55cc4497e041', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='auto2':
            k=exp/'L082-session2'
            version='7.3.8-g0345d-auto2'
            pins={'Image': '9caf5f67ab7380f9503df60e889e233a68811aca254a109f07ceb63641471589', 'kernel.config': 'acc75f7cc38a7010c19d313a227f1f7e9515686c7957de67db91f27e8df2c849', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='fast1':
            k=exp/'L083-fast'
            version='7.3.8-g0345d-fast1'
            pins={'Image': '5056f684ce9135fb445f3aa2d5c4aa8f32af3404cad85a95823628503a6ad965', 'kernel.config': '0edf2a9d27502dfe095c26de0dfd4cf33af65c6405d4e43c6021150f7fe59163', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='load1':
            k=exp/'L084-gpu'
            version='7.3.8-g0345d-load1'
            pins={'Image': '9d7d826b4f6120aefd3db4bf9c62e3170ae7d2ad75e2e6487740661d382179c6', 'kernel.config': 'fa55ded3e7280661b8a6379f603b59d6b81864e731c5f63df6ba52229b1ea183', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='live1':
            k=exp/'L085-mobile'
            version='7.3.8-g0345d-live1'
            pins={'Image': '3acf97c0c222aa7c2c330c36cdd620b670f3cc706df57e2a4ad7a79ae11eeef4', 'kernel.config': '4a440a03b92290689d778786f555f3fb3754c45ad0d918d597cf2a83934c5a09', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='live2':
            k=exp/'L085-debug'
            version='7.3.8-g0345d-live1'
            pins={'Image': '3acf97c0c222aa7c2c330c36cdd620b670f3cc706df57e2a4ad7a79ae11eeef4', 'kernel.config': '4a440a03b92290689d778786f555f3fb3754c45ad0d918d597cf2a83934c5a09', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='key1':
            k=exp/'L086-power'
            version='7.3.8-g0345d-key1'
            pins={'Image': '6ff39c74f7047ef0d7d629ecc8c3665aac9659ebb1cddef28a59734f12791f90', 'kernel.config': '6c0f15780a97c17fb88c3d355ef66766aa5b03d348c0c971a8d1e43f87abb2cc', 'mob1.dtb': 'bea44ee012a537e8af4c50b4e4eea4dba9802c54fd41e81c3b0ca580d1c4681a'}
        if profile=='step1':
            k=exp/'L087-dvfs'
            version='7.3.8-g0345d-key1'
            pins={'Image': '6ff39c74f7047ef0d7d629ecc8c3665aac9659ebb1cddef28a59734f12791f90', 'kernel.config': '6c0f15780a97c17fb88c3d355ef66766aa5b03d348c0c971a8d1e43f87abb2cc', 'mob1.dtb': 'a8a1ecec70c4792ca00d3d242c594effa4736ae0cbce9872dc4faaa135b4827b'}
        if profile=='step2':
            k=exp/'L087-display'
            version='7.3.8-g0345d-key1'
            pins={'Image': '2de2dc4913257b93ffc56c24fd2da658b59869e74d6713194ee2f996f03c1fc6', 'kernel.config': '6c0f15780a97c17fb88c3d355ef66766aa5b03d348c0c971a8d1e43f87abb2cc', 'mob1.dtb': 'a8a1ecec70c4792ca00d3d242c594effa4736ae0cbce9872dc4faaa135b4827b'}
        if profile=='step3':
            k=exp/'L087-sample'
            version='7.3.8-g0345d-key1'
            pins={'Image': '1ea54e2bb1ec8eb01ea1cc030d938b53298b211bde75b5e7df0e52581450c2d7', 'kernel.config': '6c0f15780a97c17fb88c3d355ef66766aa5b03d348c0c971a8d1e43f87abb2cc', 'mob1.dtb': 'a8a1ecec70c4792ca00d3d242c594effa4736ae0cbce9872dc4faaa135b4827b'}
        if profile=='max1':
            k=exp/'L088-max'
            version='7.3.8-g0345d-key1'
            pins={'Image': '1ea54e2bb1ec8eb01ea1cc030d938b53298b211bde75b5e7df0e52581450c2d7', 'kernel.config': '6c0f15780a97c17fb88c3d355ef66766aa5b03d348c0c971a8d1e43f87abb2cc', 'mob1.dtb': 'f11f713901efc17d28aa573cc20fd6d5fca6878c68f5cb0a0df5863fd24aa713'}
        if profile=='chg1':
            k=exp/'L089-charge'
            version='7.3.8-g0345d-key1'
            pins={'Image': '51c36b74458a1eead92499f3f408d2eaad013af509a90d9e1d1ead8f082f2ebe', 'kernel.config': '6c0f15780a97c17fb88c3d355ef66766aa5b03d348c0c971a8d1e43f87abb2cc', 'mob1.dtb': 'a8a1ecec70c4792ca00d3d242c594effa4736ae0cbce9872dc4faaa135b4827b'}
        if profile=='chg2':
            k=exp/'L089-replug'
            version='7.3.8-g0345d-key1'
            pins={'Image': '8f35cf4c7001acaa9ba306090de63dd73fde9cd44e1d3cbd3d6d3c4d3789eb63', 'kernel.config': '6c0f15780a97c17fb88c3d355ef66766aa5b03d348c0c971a8d1e43f87abb2cc', 'mob1.dtb': 'a8a1ecec70c4792ca00d3d242c594effa4736ae0cbce9872dc4faaa135b4827b'}
        if profile=='perf1':
            k=exp/'L090-perf'
            version='7.3.8-g0345d-key1'
            pins={'Image': '8f35cf4c7001acaa9ba306090de63dd73fde9cd44e1d3cbd3d6d3c4d3789eb63', 'kernel.config': '6c0f15780a97c17fb88c3d355ef66766aa5b03d348c0c971a8d1e43f87abb2cc', 'mob1.dtb': 'f11f713901efc17d28aa573cc20fd6d5fca6878c68f5cb0a0df5863fd24aa713'}
        if profile=='mob2':
            k=exp/'L092-mobile'
            version='7.3.8-g0345d-key1'
            pins={'Image': '77171b012866772175b92b6ba6b7002b491576c07f668ad1104330baeed0709b', 'kernel.config': 'b442a59995f97058295fc3b2a4cb14472759800632b26c2c7809f62532f7e5ae', 'mob1.dtb': '9fe688fa75098df11323e85de173879a280204b435e527f8b1d194b897fa6b2f'}
        if profile=='mob3':
            k=exp/'L092-blue'
            version='7.3.8-g0345d-key1'
            pins={'Image': '77171b012866772175b92b6ba6b7002b491576c07f668ad1104330baeed0709b', 'kernel.config': 'b442a59995f97058295fc3b2a4cb14472759800632b26c2c7809f62532f7e5ae', 'mob1.dtb': '9fe688fa75098df11323e85de173879a280204b435e527f8b1d194b897fa6b2f'}
        if profile=='mob4':
            k=exp/'L093-mobile'
            version='7.3.8-g0345d-key1'
            pins={'Image': 'a79b65810617523fc8df93c58ab16b8d09d6a879c4663e97c7b9bfd27d4374ad', 'kernel.config': 'b442a59995f97058295fc3b2a4cb14472759800632b26c2c7809f62532f7e5ae', 'mob1.dtb': 'f05634e0fc083108fcac19208b05cf7264b0722e984070b0ba23f2011d15a774'}
        if profile=='pm1':
            k=exp/'L094-session'
            version='7.3.8-g0345d-key1'
            pins={'Image': 'a79b65810617523fc8df93c58ab16b8d09d6a879c4663e97c7b9bfd27d4374ad', 'kernel.config': 'b442a59995f97058295fc3b2a4cb14472759800632b26c2c7809f62532f7e5ae', 'mob1.dtb': 'f05634e0fc083108fcac19208b05cf7264b0722e984070b0ba23f2011d15a774'}
        if profile=='pm2':
            k=exp/'L094-check'
            version='7.3.8-g0345d-key1'
            pins={'Image': 'a79b65810617523fc8df93c58ab16b8d09d6a879c4663e97c7b9bfd27d4374ad', 'kernel.config': 'b442a59995f97058295fc3b2a4cb14472759800632b26c2c7809f62532f7e5ae', 'mob1.dtb': 'f05634e0fc083108fcac19208b05cf7264b0722e984070b0ba23f2011d15a774'}
        if profile=='pwr3':
            k=exp/'L123-torch'
            version='7.3.8-g0345d-key1'
            pins={'Image': '779d77f6332a5492a9daf797e92cd46d23a9efc05e2a94512156e08ab5c01eda', 'kernel.config': '9e18eec43ac4a9c9e0c9b703dcf7a272f0624dbf3055c8e2255e840a418b2dd8', 'mob1.dtb': 'ccb9ff477fcc3a87746df2304abdfc5954cf66d374fb1e396bb17821718dd9a4'}
        if profile=='aud1':
            k=exp/'L095-audio'
            version='7.3.8-g0345d-key1'
            pins={'Image': '6873f01742a01c7f4b60175b4cf11b0fca63803a5c507c1b6f8579c0ffc0a20a', 'kernel.config': '7192937312cd3c34631372b45bdfaedce8e9c49c0346724e29e33a753cc2325c', 'mob1.dtb': 'a63fd51bec8c9f726ab1b9ff10abdb5d7bdbefdf2d346ae1cbdde83e55843259'}
        if profile=='aud2':
            k=exp/'L095-audlog'
            version='7.3.8-g0345d-key1'
            pins={'Image': '6873f01742a01c7f4b60175b4cf11b0fca63803a5c507c1b6f8579c0ffc0a20a', 'kernel.config': '7192937312cd3c34631372b45bdfaedce8e9c49c0346724e29e33a753cc2325c', 'mob1.dtb': 'a63fd51bec8c9f726ab1b9ff10abdb5d7bdbefdf2d346ae1cbdde83e55843259'}
        if profile=='aud3':
            k=exp/'L095-qrtr'
            version='7.3.8-g0345d-key1'
            pins={'Image': 'afcc080e4ece730b1df0cc1d364a79d7111b0f09108dbe4ca5890e6f07291736', 'kernel.config': 'acc9935e7f2c8ff1d833e1e79236a35538ac013c2a9376b7d766d628a9d4ab3c', 'mob1.dtb': 'a63fd51bec8c9f726ab1b9ff10abdb5d7bdbefdf2d346ae1cbdde83e55843259'}
        if profile=='mob1':
            k=exp/'L080-mobile'
            version='7.3.8-g0345d-mob1'
            pins={'Image': '1bbcfcaa61e18e19d164687a4ab84ca0f0787452b1aaebc42c58ec0deeb5e25a', 'kernel.config': '3d78ddbef323d009a8ee7c769b679b3a34d709e6a926d6d5de5d9bdab51cace3', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='data1':
            k=exp/'L081-persist/rw'
            version='7.3.8-g0345d-data1'
            pins={'Image': '635aa49b008d5a461576cc7f40859a9cbb1875bdc77ed97775cad9c06553fce8', 'kernel.config': 'ae0e90477039080ccb63110ff1127e5b848e7a9253c26250da85b5a4c82bfd48', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='pwm1':
            k=exp/'L083-ufs'
            version='7.3.8-g0345d-pwm1'
            pins={'Image': '69facaa358bc9a1da8bc2126510d464ab43eb8f8b1078440416671d681ec1327', 'kernel.config': '2555c05cb61f58ba35477ed636a0e5e134a5e0cd11df122658aba2777c48ba8f', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='hs1':
            k=exp/'L091-hs'
            version='7.3.8-g0345d-pwm1'
            pins={'Image': '8f2e557a3e9e2c740c45172e1e3ec8983ddf61a9db02cb9ca38ad6e8b09c7c49', 'kernel.config': '2555c05cb61f58ba35477ed636a0e5e134a5e0cd11df122658aba2777c48ba8f', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='hs3':
            k=exp/'L091-g3'
            version='7.3.8-g0345d-pwm1'
            pins={'Image': '32e84fb4cce8cbae9c5660148d3b778e20047c5f3bebb14d725023f3f65c045b', 'kernel.config': '2555c05cb61f58ba35477ed636a0e5e134a5e0cd11df122658aba2777c48ba8f', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='wake1':
            k=exp/'L093-wake'
            version='7.3.8-g0345d-pwm1'
            pins={'Image': 'db5da376de9ea3c7ba0175e4b3056f867377891db0fc3ea96e4edd449af766ac', 'kernel.config': '2555c05cb61f58ba35477ed636a0e5e134a5e0cd11df122658aba2777c48ba8f', 'mob1.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='wake2':
            k=exp/'L093-panel'
            version='7.3.8-g0345d-pwm1'
            pins={'Image': 'db5da376de9ea3c7ba0175e4b3056f867377891db0fc3ea96e4edd449af766ac', 'kernel.config': '2555c05cb61f58ba35477ed636a0e5e134a5e0cd11df122658aba2777c48ba8f', 'mob1.dtb': 'd4783869272c54a9d7dc2796c6b6485ddd3737e54ad796aa48da61441d687cc9'}
        if profile=='idle11':
            k=exp/'L076-power/v11'
            version='7.3.8-g0345d-idle11'
            pins={'Image': '4e9d2f9c4b36a473224b533d49fc9f19fbf2b8c6687c5dc85ef080afed281dfd', 'kernel.config': 'c63091e96913f2769d430fe098a216f1caa924011b315b0cb40c56c84fb38109', 'idle11.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='idle10':
            k=exp/'L076-power/v10'
            version='7.3.8-g0345d-idle10'
            pins={'Image': '3412c01ef88406c57b504a62c27e9c2a79748f6c96dbfb2b7f8c10e720185851', 'kernel.config': '2bd791badfc3f61d8b88b7faf009abdd42e3e5252addc46d2f20a15b625bc178', 'idle10.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='idle9':
            k=exp/'L076-power/v9'
            version='7.3.8-g0345d-idle9'
            pins={'Image': '2717a491e3962c25e9797172fed248fdbfa5eb6c4b8395f70274d93defa788e4', 'kernel.config': '3c92f4ceeb70a07d83a1ec401aa630946fea1dabc40ac7e8c269da1f37156739', 'idle9.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='idle8':
            k=exp/'L076-power/v8'
            version='7.3.8-g0345d-idle8'
            pins={'Image': 'a9c9139a6e908b8ee02786f00dbb07f3fab1f4629602f8fa1477a762ca24997d', 'kernel.config': 'bf91dfd79efcba453795e2eb6e8f7dae11f8b113d916a2747b454e9c13b7adfe', 'idle8.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='idle7':
            k=exp/'L076-power/v7'
            version='7.3.8-g0345d-idle7'
            pins={'Image': '178dee8ffe06432729762a4b766360309736c2c0b3a4da257be0d72acbb82079', 'kernel.config': '829e282de90849cff1ff529d50d08b8c9025324c93c573675e69c358f7b3e169', 'idle7.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='idle6':
            k=exp/'L076-power/v6'
            version='7.3.8-g0345d-idle6'
            pins={'Image': '37346661bb30eb2729cfb0fe40cf0c0ad8b6d69aae2f915fe964c6e007bc2a6c', 'kernel.config': '3e2f483f1055b04aa56eca673651f88e07b00149af48217ce7fe71725ceea603', 'idle6.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='idle5':
            k=exp/'L076-power/v5'
            version='7.3.8-g0345d-idle5'
            pins={'Image': 'bd3cd718716fd3fb474c6d9814893082276849bbc458d2547755cd682dde7579', 'kernel.config': '4e58fd58de3dd5ee15c9012642539c828f47724355f99ffbca11fb5fa3889948', 'idle5.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='idle4':
            k=exp/'L076-power/v4'
            version='7.3.8-g0345d-idle4'
            pins={'Image': '525addb5ecff37077fb7097e8e107d4a4a13371152cc2841bfe08e51cdd6100a', 'kernel.config': '3bcdfb6bc4b2f7277c6b9189872b68ce4bac26a678b192bad97c5273e7a66bef', 'idle4.dtb': '8d9797add6e1f2724da79101582fe040a7b73eb77bdbaef4778c92e89fde2963'}
        if profile=='idle3':
            k=exp/'L076-power/v3'
            version='7.3.8-g0345d-idle3'
            pins={'Image': '5613eeb32f6d16c0ef69a56e4047e7befa0c9a8251ed3dd0c7edfd6b70cfcbd0', 'kernel.config': '2700292aee0206d1c5278f6cbc166355e66e9e4e1aa62e9eacba5203d95ec6d8', 'idle3.dtb': '367351c2cb08eadd7b9ff618a2b73c0140ccc0d6e3e6e7b1400560cd54e01406'}
        if profile=='idle2':
            k=exp/'L076-power/v2'
            version='7.3.8-g0345d-idle2'
            pins={'Image': '7363263f0fe61f1826988642515d1a857126d1562c9601e93f9665399cf17b6c', 'kernel.config': 'f8c6b665f979ee3457eac0cb9be097c75a1a81e76577b9b437e6a10e3ec2acc7', 'idle2.dtb': '367351c2cb08eadd7b9ff618a2b73c0140ccc0d6e3e6e7b1400560cd54e01406'}
        if profile=='idle1':
            k=exp/'L076-power'
            version='7.3.8-g0345d-idle1'
            pins={'Image': 'dfa0a9fdeedd9b72c64cfed07398b0400345398fb015e436779b82ad840b52e3', 'kernel.config': '3eff00e17d2a62015477a5bca6c6fadda3a2d09261470d7b2fb2acd9d61c43ea', 'idle1.dtb': '8e6f14d5e205c182ca026c8310d1e77d6ba81f6ea2816d3a44abda6d6b3744dd'}
        if profile=='wifi13':
            k=exp/'L075-wifi/v13'
            version='7.3.8-g0345d-wifi13'
            pins={'Image': '2056243f0ac305580e0a6b6f58d182650dff20b98935ba271a2563326bb3abdf', 'kernel.config': 'd3f0c10b7ae30a10bf921b76d27de3f18916cd679f4b4af67743debd979474ee', 'wifi13.dtb': '8e6f14d5e205c182ca026c8310d1e77d6ba81f6ea2816d3a44abda6d6b3744dd'}
        if profile=='wifi12':
            k=exp/'L075-wifi/v12'
            version='7.3.8-g0345d-wifi12'
            pins={'Image': 'ba1563e75e9540b1ad0f37de9a9e35c4896152eda4f5456c1e8c91483026f365', 'kernel.config': '2c674ee07e426c3180a527a50c900c78f155c3030f0881a876d614093b587f40', 'wifi12.dtb': '8e6f14d5e205c182ca026c8310d1e77d6ba81f6ea2816d3a44abda6d6b3744dd'}
        if profile=='wifi11':
            k=exp/'L075-wifi/v11'
            version='7.3.8-g0345d-wifi11'
            pins={'Image': '517f69a8627dac6190827c60020131404bbebf0ea84f623d84fdb589f62919da', 'kernel.config': '65c495953d7ce288aaa61d08a655ff3c873f0cdc107d6a7f49dfebe4847bf94d', 'wifi11.dtb': '8e6f14d5e205c182ca026c8310d1e77d6ba81f6ea2816d3a44abda6d6b3744dd'}
        if profile=='wifi10':
            k=exp/'L075-wifi/v10'
            version='7.3.8-g0345d-wifi10'
            pins={'Image': '1a1fae49be5368a14ba548443934490085fc0304700dbd4068887fad14cf1387', 'kernel.config': '40bd57723c3b424e2875840b0e2490777826200ad9a326a1e26f58eac0c6c9c8', 'wifi10.dtb': '8e6f14d5e205c182ca026c8310d1e77d6ba81f6ea2816d3a44abda6d6b3744dd'}
        if profile=='wifi9':
            k=exp/'L075-wifi/v9'
            version='7.3.8-g0345d-wifi9'
            pins={'Image': 'f0dd216b142584c460b1b3b6a585dae871f3b11dc8bdff63c9244fa5b5140a7c', 'kernel.config': '637b35174848847ac921298434a579666e228c995e0ade86a85123c1bb9a947a', 'wifi9.dtb': '50ff1865433a484b053b7fca66d7fe368749838ecae5048bc6e9ca866b919a1b'}
        if profile=='wifi8':
            k=exp/'L075-wifi/v8'
            version='7.3.8-g0345d-wifi8'
            pins={'Image': 'f47128ce447b9e03e2e4259e7dda251d77fde33ffa880c6cea36202e3e633ee5', 'kernel.config': '0b548aaefd527a373d95dacba46e1716ee5ab97fe578d01f30c34b3f2f88a44a', 'wifi8.dtb': '50ff1865433a484b053b7fca66d7fe368749838ecae5048bc6e9ca866b919a1b'}
        if profile=='wifi7':
            k=exp/'L075-wifi/v7'
            version='7.3.8-g0345d-wifi7'
            pins={'Image': '111794ae51c14aa610ef8229b16b5d44aabd7c3fbad815249cac0a4fe5af0191', 'kernel.config': '28e6a0b30473570b4c6d7e3df3f43a0bd61dcd066e3b40cbff2265c47a5b7f36', 'wifi7.dtb': 'a7374ff58e678a735667d1e0c03c3912ea6feffd3d3a05a4ec88bdf20c46c45f'}
        if profile=='wifi6':
            k=exp/'L075-wifi/v6'
            version='7.3.8-g0345d-wifi6'
            pins={'Image': 'b3586b1f2ec264668ce1a8a0984063be69b111b11b8057f7ed4be5cc215a4e90', 'kernel.config': 'ff0852824a75d05a940e04d474573463b4ee60554e05ce570520a8d72267cd73', 'wifi6.dtb': 'a7374ff58e678a735667d1e0c03c3912ea6feffd3d3a05a4ec88bdf20c46c45f'}
        if profile=='wifi5':
            k=exp/'L075-wifi/v5'
            version='7.3.8-g0345d-wifi5'
            pins={'Image': 'a7a27a23087f674b65f46fcb362067b571f03c1cd294cad128bb1b157e88a86a', 'kernel.config': '9bd93a1d863dabfe6a78a2b36d9b8bfbcc286743e96acf5bdb08b3b571760b71', 'wifi5.dtb': 'a7374ff58e678a735667d1e0c03c3912ea6feffd3d3a05a4ec88bdf20c46c45f'}
        if profile=='wifi4':
            k=exp/'L075-wifi/v3'
            version='7.3.8-g0345d-wifi3'
            pins={'Image': '3b4117e686be073b19c6c8f59d787b6164460ade1e5d770a04625d289c1c233c', 'kernel.config': 'bc6d9df4e2fe39a7b85725d4a8655d40d43f00c078cd8f4e97784feb9e55741f', 'wifi4.dtb': 'a7374ff58e678a735667d1e0c03c3912ea6feffd3d3a05a4ec88bdf20c46c45f'}
        if profile=='wifi3':
            k=exp/'L075-wifi/v3'
            version='7.3.8-g0345d-wifi3'
            pins={'Image': '3b4117e686be073b19c6c8f59d787b6164460ade1e5d770a04625d289c1c233c', 'kernel.config': 'bc6d9df4e2fe39a7b85725d4a8655d40d43f00c078cd8f4e97784feb9e55741f', 'wifi3.dtb': '9e0193be385eedd3d193d128af3cdcac48e39f67a98a4ae23cee6ce6c06220bf'}
        if profile=='wifi2':
            k=exp/'L075-wifi'
            version='7.3.8-g0345d-wifi1'
            pins={'Image': 'a0ad9fb4d4090735214cc4e560709138f7f8ce20354b059ae44d4457c04be0ff', 'kernel.config': '8a9065fdc8854749d69b7544c6b28bd4fd03d6075be8e2c5e4d774f9efc1baf6', 'wifi2.dtb': '433cffddfd722d8522d55c73dc6327ed27175aec317f3516590de9bff72acf10'}
        if profile=='wifi1':
            k=exp/'L075-wifi'
            version='7.3.8-g0345d-wifi1'
            pins={'Image': 'a0ad9fb4d4090735214cc4e560709138f7f8ce20354b059ae44d4457c04be0ff', 'kernel.config': '8a9065fdc8854749d69b7544c6b28bd4fd03d6075be8e2c5e4d774f9efc1baf6', 'wifi1.dtb': '9a7e9514afd8fd83bd1208f650358638b7baa272058de147fecfbbbc8e5aa379'}
        if profile=='kms24':
            k=exp/'L070-session'
            version='7.3.8-g0345d-kms24'
            pins={'Image': '2636c01bf369fe01a06049285f52416f45687ee6708dc98fa27867a7db77a536', 'kernel.config': '3053f105a98526b5151a90aa3edae0955ad43ab12895da031f93ed363c01f7d8', 'kms24.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='kms23':
            k=exp/'L069-suite'
            version='7.3.8-g0345d-kms23'
            pins={'Image': 'c9e2dd61563575dca9cd6bd92b60c67308773e860096d9d12e6047be396d8fa9', 'kernel.config': '4b7d8f2017706e88026d2b292d3d0aba4f7e4ad7a29138b42b9179b1c9c3bf5a', 'kms23.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='kms22':
            k=exp/'L069-stream'
            version='7.3.8-g0345d-kms22'
            pins={'Image': 'e8459aa3cee5c360584dc540d5ca8a421b7867bb01be42aeeaefe4a9505bc9e3', 'kernel.config': 'af3601f764fc71a0b8c0ea01ae8a22027adc88d449a38c353299192112cf49bb', 'kms22.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='kms21':
            k=exp/'L069-nonblock'
            version='7.3.8-g0345d-kms21'
            pins={'Image': '959d48e71a8de9bf909bfb51d043f7e406011911e159788fe9a3ef36ad15670a', 'kernel.config': '45cd2355e448be1a4d31dc5221660ab723a1990a322f1ac58d58fc17ad15b5af', 'kms21.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='kms20':
            k=exp/'L069-plane'
            version='7.3.8-g0345d-kms20'
            pins={'Image': 'e16dd494d2f56bc3afd03d8356883bb7690e8071ef0f557081afa3d174dd634d', 'kernel.config': '95783f36781a3829e544e876a82f5deed00bac273c6c07e5faf0042f7b5fc53a', 'kms20.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='kms19':
            k=exp/'L069-atomic'
            version='7.3.8-g0345d-kms19'
            pins={'Image': '925c71df8fd077100fea5f82eba0ee113d2ae54addbf9a3c26219d1b7e97507e', 'kernel.config': '8f2861dcdd24f0907c7111103f6dd945c3b2470105bbd285414e6be15612eca5', 'kms19.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='kms18':
            k=exp/'L069-irq'
            version='7.3.8-g0345d-kms18'
            pins={'Image': '370d812fe59faf559ed3456f2dfd260add4acae994b275af984bed9c95fac6a3', 'kernel.config': 'e8e8f90bb2bc019d8f0d0f571697c363b311a8b49583fb2fcea1a63ac872b846', 'kms18.dtb': '94520e361a03956a429e0e18c6d266abf58c5a693f63aa473439c8cfeab211e0'}
        if profile=='kms17':
            k=exp/'L069-events'
            version='7.3.8-g0345d-kms17'
            pins={'Image': '995b3717bc82dfc4a5ea8001f3ca23d870aeb2c4f7b619499e6ddc6b882ad88a', 'kernel.config': 'dd57fd57db89e89eb9150a0b9a4d1c733a6f7bbc122936b52c4e71ba0562ffea', 'kms17.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms16':
            k=exp/'L069-vsync'
            version='7.3.8-g0345d-kms16'
            pins={'Image': '3965bbc444648d4bcdd44febd9b56c938f560f0a822537dfb25088eacca31365', 'kernel.config': 'bfd78533472aa444b1634b953d2d010bb418cc549067bdd559504cc41a6ceba5', 'kms16.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms15':
            k=exp/'L069-live'
            version='7.3.8-g0345d-kms15'
            pins={'Image': 'eaff694293599db9a8024a48dd29edf3206ea234b81dcdc4a2684fe8ae4d7c07', 'kernel.config': 'd12e9fba1d2432b0815d0455f73fda1206094c0cc36265aba5cbc4d20e7aa2d0', 'kms15.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms14':
            k=exp/'L069-flip'
            version='7.3.8-g0345d-kms14'
            pins={'Image': 'f80ccd3672f029291ed986942e86ed605b3c015286de62734f38f1d2c36c5ca6', 'kernel.config': '50d96b230da20133018457837a30e0b0c28ea552733e223c79b2f900b9244590', 'kms14.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms13':
            k=exp/'L069-present'
            version='7.3.8-g0345d-kms13'
            pins={'Image': 'd1d379076fc198e7c634bf3e47a5b008cfb38d60350c442655912c503b478f27', 'kernel.config': 'a0cb707704f4e1a55c0781acf7df34fce28d14c611e476333251bea4b315bb63', 'kms13.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms12':
            k=exp/'L069-xrgb'
            version='7.3.8-g0345d-kms12'
            pins={'Image': 'b2499df4195abba805e8c0c6a8f56bc08a2f72dcbc1aba7c01fdfa1d94bbf905', 'kernel.config': '0d1c65524fdfe8dc7d3d029df655f8282fa3534b07d219b723924e3ebc5cc769', 'kms12.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms11':
            k=exp/'L069-pitch'
            version='7.3.8-g0345d-kms11'
            pins={'Image': '59ff7645a12046bfae6d5d973c967ecb4ffc6e06d395d4a79e0b92cb98532108', 'kernel.config': '4d90674aafc67feef193c143c06d9183bfad113f6706f2dd8e4955658cde6ede', 'kms11.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms10':
            k=exp/'L069-addr'
            version='7.3.8-g0345d-kms10'
            pins={'Image': '650fc7813b866b02493d980b24447f6ec29fecbf76d5d8f55304cedf110dc8df', 'kernel.config': '82b8bfe636e00d7ec5eaeb138735c85d25b4b5bb4a2e9d6161519cb71885a644', 'kms10.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms9':
            k=exp/'L069-cb0'
            version='7.3.8-g0345d-kms9'
            pins={'Image': '3de1a1c8994e1160c0d0b0dd42e833a82ea13613ca86572df349aa59b8732915', 'kernel.config': '4bc4a9beb98ff08000042b9fe56fa1a903301152298d5bed1413e11a09718a1f', 'kms9.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms8':
            k=exp/'L069-route'
            version='7.3.8-g0345d-kms8'
            pins={'Image': 'd73053ec67d2739ed3c2401e036fca5f086cdea7a143b09c8b8c462f2f92aa9a', 'kernel.config': '0bc70cb96976fc44559ef62aa2061baafaf1ba0ce092cdd095ba0d7b1b424613', 'kms8.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        if profile=='kms7':
            k=exp/'L069-bw'
            version='7.3.8-g0345d-kms7'
            pins={'Image': '5e74e825353086e3da8364ec8dcf515301422249e3b872f902bae81d0cb03bae', 'kernel.config': '3689d51a270dc1f8a13141e5cef5ff48493735ac16c5ca258c4d58837606d334', 'kms7.dtb': 'ef5b798ce4ff2fc542eee35ef4ded3178f2f284f6af48d305264572ec64fbc77'}
        # Reuse L031's immutable safety checks after validating the exact release.
        check_cfg=workspace/'ufs-policy.config'
        release='CONFIG_LOCALVERSION="'+version.removeprefix('7.3.8')+'"'
        cfg=(k/'kernel.config').read_text()
        require([line for line in cfg.splitlines() if line.startswith('CONFIG_LOCALVERSION=')]==[release],'bad config release')
        check_cfg.write_text(cfg.replace(release,'CONFIG_LOCALVERSION="-g0345d-ufs-ro"'))
        run('python3',exp/'L123-torch'/'check-config.py',check_cfg,*(['net1'] if profile=='net1' else ['root1'] if profile in ('cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3','mob1','data1','pwm1','hs1','hs3','wake1','wake2','idle11','idle10','idle9','idle8','idle7','idle6','idle5','idle4','idle3','idle2','idle1','wifi13','wifi12','wifi11','wifi10','wifi9','wifi8','wifi7','wifi6','wifi5','wifi4','wifi3','wifi2','wifi1','net2','net1','kms24','kms23','kms22','kms21','kms20','kms19','kms18','kms17','kms16','kms15','kms14','kms13','kms12','kms11','kms10','kms9','kms8','kms7','kms6','kms5','kms4','kms3','kms2','kms1','gpu3','gpu2','gpu1','bl2','bl1','float1','battery1','power1','smp1','root1') else []))
        dt=next(f for f in pins if f.endswith('.dtb'))
        init_sha='084b65a3c100e45b1de540cfc9339283e5d0a41c3b13f5ff95f91b77be649c83'
        if profile in ('cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3','mob1','data1','pwm1','hs1','hs3','wake1','wake2','idle11','idle10','idle9','idle8','idle7','idle6','idle5','idle4','idle3','idle2','idle1','wifi13','wifi12','wifi11','wifi10','wifi9','wifi8','wifi7','wifi6','wifi5','wifi4','wifi3','wifi2','wifi1','net2','net1','kms24','kms23','kms22','kms21','kms20','kms19','kms18','kms17','kms16','kms15','kms14','kms13','kms12','kms11','kms10','kms9','kms8','kms7','kms6','kms5','kms4','kms3','kms2','kms1','gpu3','gpu2','gpu1','bl2','bl1','float1','battery1','power1','smp1','root1'):
            r=exp/'root-ro1-prep'
            init_sha='9a863507e9cd00df213c50853f7fe79912bc6e9865c6d9e5cda564f38898f6dc'
            if profile in ('gpu1','gpu2','gpu3','kms1','kms2','kms3','kms4','kms5','kms6','kms7','kms8','kms9','kms10','kms11','kms12','kms13','kms14','kms15','kms16','kms17','kms18','kms19','kms20','kms21','kms22','cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3','mob1','data1','pwm1','hs1','hs3','wake1','wake2','idle11','idle10','idle9','idle8','idle7','idle6','idle5','idle4','idle3','idle2','idle1','wifi13','wifi12','wifi11','wifi10','wifi9','wifi8','wifi7','wifi6','wifi5','wifi4','wifi3','wifi2','wifi1','net2','net1','kms24','kms23'):
                r=k
                init_sha='5072f866620ed7162d44289701b64caaaeb3277b60590b0c455fbf930a4d48cb' if profile in ('mob1','data1','pwm1','hs1','hs3','wake1','wake2') else '312e311134441fef63dd19da37a15efb712034bbf678b9a6a21b71503450d088' if profile in ('idle8','idle9','idle10','idle11') else 'a30b9a8b3128370eb9a0c70db44088b06cb5671c9d5f47fa523fc3dd9d10f40e'
    else:
        k=Path((wdt/('build.path' if num==1 else 'rebuild.path')).read_text().strip())
        pins={line.split()[1]:line.split()[0] for line in (wdt/'output.sha256').read_text().splitlines()}
        r=Path((base/f'root-{num}.path').read_text().strip()) if not locked else exp/'persistent-prep'
        dt='wdt.dtb'
        init_sha='4378ba9e3c234d46cb288a9e8ae3466a45445561ee506026ebee6d1174623a58'
    if profile=='thermal':
        version+='-tmon1'
        dt='thermal.dtb'
        k=exp/'thermal-prep'
        pins={'Image':'2451a8ebeb9b5151652f4d2ed58ff7719f5d934c0a9b08578be3b1809d680e72',
              dt:'0315225f52bf6cc5b0cbbf6e35ad8086df60f45b6140a80106875098f4a9cf56',
              'kernel.config':'c74c516b9db589184da988fa020c2658348e9897422212b720cde0c18765cc4e'}
        r=ufs
        init_sha='084b65a3c100e45b1de540cfc9339283e5d0a41c3b13f5ff95f91b77be649c83'
    if smp and not storage:
        version+='-tmon2'
        dt='smp-thermal.dtb'
        k=exp/'smp-thermal-prep'
        pins={'Image':'398dfdcf181e01b67ed1fa4192d5032c5558d8edd58b13f407428a4c2e2e533e',
              dt:'0315225f52bf6cc5b0cbbf6e35ad8086df60f45b6140a80106875098f4a9cf56',
              'kernel.config':'526e0584a8faa1a2daaa4d4a37a92e0185f340587fb42c0220a3adc470bb6998'}
        r=ufs
        init_sha='084b65a3c100e45b1de540cfc9339283e5d0a41c3b13f5ff95f91b77be649c83'
    source_init=root/f'debian/init-{tag}.c'
    if profile=='net1':
        source_init=k/'init.c'
        init_sha='bb2c33d9b373bc9a2d8aa03feb4adc2eadd45f025eb4febfbb27aaa824ddaea9'
    if locked:
        if profile=='p8':
            version+='-p8'
            r=k=exp/'persistent-p8-prep'
            dt='power.dtb'
            pins={'Image':'9788bb2fee51d912caadac2302ee46f21afb596b4e7168f24f57c07c52ccbe7c',
                  dt:'71ab7747b2fec269e66259251fc88feaab6562520c0d95317b9a408ee85f664c',
                  'kernel.config':'9b1b13efccddd3061af959801b552e7b65e2edc12d522c3d370a831a2c31adfd'}
        if profile=='p7':
            version+='-p7'
            r=k=exp/'persistent-p7-prep'
            dt='power.dtb'
            pins={'Image':'f9ffbe96d300fa0f07702bdc12403aaa468f8b7efd227330f4eca9fdd827b49a',
                  dt:'71ab7747b2fec269e66259251fc88feaab6562520c0d95317b9a408ee85f664c',
                  'kernel.config':'ab60f5221f647ffd372f792a9dd4be7cc35d51421bdefca449862c1d8cf2511c'}
        if profile=='p6':
            version+='-p6'
            r=k=exp/'persistent-p6-prep'
            dt='power.dtb'
            pins={'Image':'fec7f8a677ad1fe28f64ffe722644d34afcb3e034cf1bdd18eb4d63d3cc5f663',
                  dt:'71ab7747b2fec269e66259251fc88feaab6562520c0d95317b9a408ee85f664c',
                  'kernel.config':'d29c1e38182d1e25c858b0bd22c903e731ff92ef92872033458c5a370636b2d2'}
        if profile=='p5': r=exp/'persistent-p5-prep'
        if profile=='p4': r=exp/'persistent-p4-prep'
        if profile=='p3': r=exp/'persistent-p3-prep'
        if profile=='p2': r=exp/'persistent-smp-prep'
        source_init=r/'init.c'
        if num==2: r=r/'reproduce'
        init_sha,source_sha={
            'p1':('e6d02ad54e430e43a2415810625b2936ff5a0dedb5588a184c8b6ad597fb93b1','25de0b612bf37b5e6817f9bc2dba745f752747616870e7c563446fa2c41a553b'),
            'p8':('402fcb6ff40b7b335d659a0fe320efab4a93f81ecd85b1c4d021ec7aec58b653','343f1fb3037a532c06619b4a934c347b3140c93ce49dcee998e48216f9d3ec34'),
            'p7':('f90da0fea44d10e898d5811d9660b91dce52b9a55f9b9fd364b019ae124a9770','f7daee9c1c3ba4c81ac22051807c0db3519d9ac0d49f6ef11993b9eae64b79f1'),
            'p6':('a35f7cdceeac450891c9cf4816162b339e267cee60cfe2f225de55e3087b0887','28eed766bb2c12583351f2be0f8745d502b518befddc335a9725496ae922530f'),
            'p5':('cdd54f20e89e9e97a45ee5367c5e1e97d8ab2aefe22d1e7e55d6ddb7cf442eaf','84ae1152fd50064fe21f75dc6a5b64ae68c251987c61a6629891f87cf1b81fae'),
            'p4':('42054fcab3b713e3f4cb690b4827e3eb45eaf70e18f59ca71a363b6fc7a41d44','6f19603327f794b198e8552fb04c73eaa71c7f05316ea576bee41c887d69ea3c'),
            'p3':('3bae649cd4b62d8852cedb44e67ecdfb2e790a7c532d727de71cdaa15883c3a0','4b7e3c15dccc4d2930cf53745fd7fa25d31f108dda83d0e49b6ae95dd45c3abf'),
            'p2':('2f6ee6d97c9b1b16b0bae7ef4b4dcdb36759952c2cc78a3ec6e0aaf0bece44d9','9e480373adc9d25be8d9af9f3019b8b3e4dd6163af1aeb1acf4403524941f9ac'),
        }[profile]
        require(sha(source_init.read_bytes())==source_sha,profile+' source drift')
        require('# CONFIG_BLOCK is not set' in (k/'kernel.config').read_text().splitlines(),profile+' must be diskless')
    tree_dir=ufs if dt=='ufs-ro.dtb' else k
    if profile=='root1': tree_dir=exp/'pmic-ro1'
    if dt=='ufs-ro4.dtb': tree_dir=exp/'ufs-ro4'
    if dt=='ufs-ro10.dtb': tree_dir=exp/'ufs-ro10'
    for name, digest in pins.items():
        require(sha(((tree_dir if name==dt else k)/name).read_bytes()) == digest, 'unexpected '+name)
    if profile=='cold2':
        source_init=k/'init.c'
        init_sha='311ad4ac01ab84433cd0774f7017264372a027446eaf46c5b81356d366e4212d'
    if profile=='auto1':
        source_init=k/'init.c'
        init_sha='4d3152a751925fe092f5a78438e24ed5793e5a4bdad6ea220a848ba2d0416ca9'
    if profile=='auto2':
        source_init=k/'init.c'
        init_sha='ffb7a62d102a47a7896bc6f91e5c21636b330aa74ab9e77510111e3ff304175c'
    if profile=='fast1':
        source_init=k/'init.c'
        init_sha='e9bd8c2a9053da4caad3227a9c5d7038e4d7601869a223dc41ded11a27e2ff77'
    if profile=='load1':
        source_init=k/'init.c'
        init_sha='6d13455d1dbda3dd875e47c0a99cd006f94594ce32fb6b92b99b25724fb3e33f'
    if profile=='live1':
        source_init=k/'init.c'
        init_sha='4ce3d19bc3ac5b0fd933b69a9673829fa70e2b637bc95204b6890418b55b78e2'
    if profile=='live2':
        source_init=k/'init.c'
        init_sha='674ef179ded5b1d3f12de4decdd1a59cbc49ac4faee7e6b68f8164e14a6c5332'
    if profile=='key1':
        source_init=k/'init.c'
        init_sha='efddf4b4167a5bc734a73cd48117e12dd45bac36bef6d688c8d0193b72cbd7c4'
    if profile=='step1':
        source_init=k/'init.c'
        init_sha='254cd2e8f739fa2f0827f5c75045bbf3763e40e79f90aa2796c709a518bf6f67'
    if profile=='step2':
        source_init=k/'init.c'
        init_sha='254cd2e8f739fa2f0827f5c75045bbf3763e40e79f90aa2796c709a518bf6f67'
    if profile=='step3':
        source_init=k/'init.c'
        init_sha='254cd2e8f739fa2f0827f5c75045bbf3763e40e79f90aa2796c709a518bf6f67'
    if profile=='max1':
        source_init=k/'init.c'
        init_sha='c4153fa338a291ce81e8cee077996cb8e828c7fb6a5362f6530604583342781c'
    if profile=='chg1':
        source_init=k/'init.c'
        init_sha='4ebcc090389037c534f93b62ff0361802828cbbfb9f6dff57a8f581f6ed20655'
    if profile=='chg2':
        source_init=k/'init.c'
        init_sha='4ebcc090389037c534f93b62ff0361802828cbbfb9f6dff57a8f581f6ed20655'
    if profile=='perf1':
        source_init=k/'init.c'
        init_sha='85bebe1f4519a3c137ec9ae240641ef71d5137471f2f54784e644b75e1ffc405'
    if profile=='mob2':
        source_init=k/'init.c'
        init_sha='72b5995066ab96cb1bafea852bb4c448bfa78555f06a0263b2bbd366e99a16cd'
    if profile=='mob3':
        source_init=k/'init.c'
        init_sha='f8a93362b8942d69173d28c319b737d53582b5cb8e8a730bfcd93cef93007425'
    if profile=='mob4':
        source_init=k/'init.c'
        init_sha='873a92c407eefeb9ea9063a5e9739c2982371a7d530b02f76afeef5a14cad743'
    if profile=='pm1':
        source_init=k/'init.c'
        init_sha='b44478c0eaf6568121eafe1ad257b88591fa6b3502142e2f03ce6b2d39b3bce0'
    if profile=='pm2':
        source_init=k/'init.c'
        init_sha='ae196d443a94dd0ed8e0034e2bf313c945f3d9f8680e07c1baf0ebb1657a21ee'
    if profile=='pwr3':
        source_init=k/'init.c'
        init_sha='0108d8796650cdec5273bf0d17c97fb4899ca02debf9fa10b955acae3f1bd718'
    if profile=='aud1':
        source_init=k/'init.c'
        init_sha='81c490624e670d7916556708065c9e67b6cdeb5da1ff46591ec1da6c825a95a8'
    if profile=='aud2':
        source_init=k/'init.c'
        init_sha='1172d252cf0cfd6c59b9726b9447ccdbe0233073878f5b53a4f36d8a7e3b8263'
    if profile=='aud3':
        source_init=k/'init.c'
        init_sha='1172d252cf0cfd6c59b9726b9447ccdbe0233073878f5b53a4f36d8a7e3b8263'
    require(sha((r/'debian-initrd.cpio.xz').read_bytes()) == init_sha, 'unexpected initrd')
    require(b'Linux version '+version.encode()+b' ' in (k/'Image').read_bytes(), 'bad release')
    require(sha(source_init.read_bytes()) == json.loads((r/'initramfs.json').read_text())['init_source_sha256'], 'wrong init')
    src=workspace/'inputs'
    src.mkdir()
    for name in ['Image','kernel.config',dt,'debian-initrd.cpio.xz','initramfs.json']:
        source=(tree_dir if name==dt else k if name in pins else r)/name
        shutil.copyfile(source,src/(tag+'.dtb' if name==dt else name))
    # Local recipe view: link all read-only shared inputs except the experiment
    # being varied. Generated scripts and payloads go only into this cache.
    scripts=workspace/'scripts'
    scripts.mkdir()
    for name in ['configs','debian','patches']:
        (workspace/name).symlink_to(root/name)
    (workspace/'experiments').mkdir()
    for name in ['L002-debian','L003-fbcon','L006-entry']:
        (workspace/'experiments'/name).symlink_to(exp/name)
    for name in ['inventory-l002-uefi.py','verify-debian-candidate.py','check-l002-map.py',
                 'package-debian-boot-image.py','qemu-l002-efi.py']:
        if name=='verify-debian-candidate.py':
            (scripts/name).write_text((root/'scripts'/name).read_text().replace('24 * 1024 * 1024','32 * 1024 * 1024').replace('exact 24 MiB','exact 32 MiB'))
        else:
            (scripts/name).symlink_to(root/'scripts'/name)
    probe=workspace/'experiments'/base.name
    shutil.copytree(base/'src',probe/'src')
    if smp:
        launch=probe/'src/Launch.c'
        require(launch.read_text().count('maxcpus=1')==1,'unexpected launch options')
        launch.write_text(replace(launch.read_text(),'maxcpus=1','maxcpus=4'))
    old=json.loads((base/'fat.json').read_text())
    def render(name, changes):
        code=(root/'scripts'/name).read_text()
        for a,b in changes:
            code=replace(code,a,b)
        (scripts/name).write_text(render_wide(name,code))
        return scripts/name
    args=[(old['sha256']['msm8996-gree-g0345d.dtb'],pins[dt])]
    if storage:
        args.append(('# CONFIG_BLOCK is not set','CONFIG_BLOCK=y'))
    if locked or profile in ('net1','cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3'):
        shutil.copyfile(source_init,src/f'init-{profile}.c')
        args.extend([('root / "debian/init-l028.c"',f'source / "init-{profile}.c"'),('provenance/init-l028.c',f'provenance/init-{profile}.c')])
    if profile in ('wifi1','wifi2','wifi3','wifi4','wifi5','wifi6','wifi7','wifi8','wifi9','wifi10','wifi11','wifi12','wifi13','idle1','idle2','idle3','idle4','idle5','idle6','idle7','idle8','idle9','idle10','idle11','mob1','data1','pwm1','hs1','hs3','wake1','wake2','cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3'):
        args.append(('# CONFIG_NET is not set','CONFIG_NET=y","CONFIG_INET=y","CONFIG_ATH10K_PCI=y","CONFIG_PCIE_QCOM=y'))
    if profile in ('net1','net2'):
        args.append(('# CONFIG_NET is not set','CONFIG_NET=y","CONFIG_INET=y","CONFIG_USB_CONFIGFS_NCM=y","CONFIG_USB_CONFIGFS_ACM=y'))
    if profile in ('kms23','kms24'):
        args.append(('# CONFIG_NET is not set','CONFIG_NET=y","CONFIG_UNIX=y","# CONFIG_INET is not set'))
    run('python3',render('fat-'+tag+'.py',args),src,probe/'out')
    shutil.copyfile(probe/'out/fat.json',probe/'fat.json')
    report=json.loads((probe/'fat.json').read_text())
    check=probe/'src/Check.c'
    code=replace(check.read_text(),old['fat_crc'],report['fat_crc'])
    sizes=[]
    for file,old_size,crc in [('Image',7635456,'1d648b62'),(tag+'.dtb',59671,'f632ed1d'),('debian-initrd.cpio.xz',old['xz_size'],old['xz_crc'])]:
        data=(src/file).read_bytes()
        sizes.append((str(old_size),str(len(data))))
        code=replace(code,str(old_size),str(len(data)))
        code=replace(code,crc,'%08x'%zlib.crc32(data))
    check.write_text(code.replace('0x1800000','0x2000000'))
    recipe=render('build-'+tag+'.sh',[(old['fat_crc'].upper(),report['fat_crc'].upper()),('g0345d-'+label+'-$variant','g0345d-'+profile+'-$variant')])
    with (workspace/'build.log').open('wb') as log:
        run('bash',recipe,stdout=log)
    fw=Path((workspace/'build.log').read_text().splitlines()[0].split(': ',1)[1])
    (workspace/'uefi').symlink_to(fw)
    run('python3',render('package-'+tag+'.py',[(old['fat_sha256'],report['fat_sha256'])]),fw)
    original=(fw/(tag+'-probe-ram.img')).read_bytes()
    original_result=json.loads((fw/'verification.json').read_text())
    image,info=build(original,original_result['outer']['sha256'])
    info['checked_ranges']=original_result['checked_ranges']
    info['version']=version
    info['profile']=profile
    (workspace/'compact-ram.img').write_bytes(image)
    (workspace/'verification.json').write_text(json.dumps(info,indent=2)+'\n')
    (workspace/'workspace').symlink_to(fw/'workspace')
    render('test-'+tag+'-chain.py',[(tag+'-probe-ram.img','compact-ram.img'),('bundle[0x16494bf:0x16494bf+407889]','bundle')])
    dtb_pages=(len((src/(tag+'.dtb')).read_bytes())+4095)//4096
    # Larger file-size immediates can shift BdsDxe code. Locate the unique
    # post-check halt (dsb sy; nop; b .) instead of assuming the L028 offset.
    bds_pe=(fw/'workspace/Build/g0345d/RELEASE_GCC5/AARCH64/BdsDxe.efi').read_bytes()
    halt_seq=bytes.fromhex('9f3f03d55f2003d5ffffff17')
    require(bds_pe.count(halt_seq)==1,'BDS halt sequence not unique')
    halt=bds_pe.index(halt_seq)+4
    halt_args=[] if halt==0xc308 else [('0xc308:0xc30c','%#x:%#x'%(halt,halt+4)),('0xc308',hex(halt))]
    # The mock AllocatePages region must hold the whole DTB copy.
    if dtb_pages>16: halt_args.append(('u.mem_map(0x5000000,0x10000)','u.mem_map(0x5000000,%#x)'%(dtb_pages*4096)))
    render('test-'+tag+'-bds.py',halt_args+[(tag+'-probe-ram.img','compact-ram.img'),('49653243',str(info['outer']['kernel_bytes'])),
         ('img[4096+3444607:49659904]', 'img[4096+3444607:4096+3852496]'),
         ('[4096+3444607:49659904]', '[4096+3444607+23368895:4096+3444607+23368895+407889]')]+sizes+([('maxcpus=1','maxcpus=4')] if smp else [])+([('(0,9,15)',f'(0,9,{dtb_pages})')] if dtb_pages!=15 else []))
    vm_args=[(old['fat_sha256'],report['fat_sha256']),('7.3.8-g0345d-l028',version)]
    if smp:
        vm_args.append(('L028 ONLINE 0','L028 ONLINE 0-3'))
    if locked:
        vm_args.extend([('"L028 / #"',f'"L028 USB debug ({profile.upper()})"' if profile in ('p4','p5','p6','p7','p8') else f'"L028 USB locked ({profile.upper()})"'),('"L028 shell:", "cannot reserve video"','"L028 shell:", "L028 / #", "cannot reserve video"')])
    if profile in ('wifi1','wifi2','wifi3','wifi4','wifi5','wifi6','wifi7','wifi8','wifi9','wifi10','wifi11','wifi12','wifi13','idle1','idle2','idle3','idle4','idle5','idle6','idle7','idle8','idle9','idle10','idle11','mob1','data1','pwm1','hs1','hs3','wake1','wake2','cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3'):
        vm_args.extend([('for _ in range(155):','early = ""\n            for _ in range(155):'),('text = read_screen(frame, font)','text = read_screen(frame, font)\n                if not args_panic_marker() and "fb0: simplefb registered!" in text and not early: early=text'.replace('not args_panic_marker()', '"Kernel panic - not syncing" not in EXPECTED')),('            return frame, text','            return frame, (early + "\\n" + text if early else text)')])
    render('qemu-'+tag+'.py',vm_args)
    shutil.copyfile(Path((base/'build-1.log').read_text().splitlines()[0].split(': ',1)[1])/'BOOTAA64.EFI',workspace/'BOOTAA64.EFI')
    expected=json.loads((base/'qemu1/result.json').read_text())['inputs_sha256']
    adapter=workspace/'BOOTAA64.EFI'
    require(sha(adapter.read_bytes())==expected['vm_adapter'] and
            sha((base/'src/Launch.c').read_bytes())==expected['launch_source'],'unexpected QEMU adapter')
    if smp:
        inc=Path.home()/'.cache/g0345d-uefi-source-snapshot-L002-20261211/Common/edk2/MdePkg/Include'
        run('clang','--target=aarch64-windows-msvc','-ffreestanding','-fno-stack-protector',
            '-mgeneral-regs-only','-fshort-wchar','-O2','-I',inc,'-I',inc/'AArch64',
            '-c',probe/'src/Vm.c','-o',workspace/'vm.obj')
        original=adapter.read_bytes()
        run('lld-link','/machine:arm64','/subsystem:efi_application','/entry:VmMain','/nodefaultlib',
            '/timestamp:0','/out:'+str(adapter),workspace/'vm.obj')
        before,after=[s.encode('utf-16le') for s in ('maxcpus=1','maxcpus=4')]
        require(original.count(before)==1 and adapter.read_bytes()==original.replace(before,after),'unexpected VM adapter change')
    else:
        require(sha((probe/'src/Launch.c').read_bytes())==expected['launch_source'],'launch changed')
    if profile=='root1':
        run('python3',r/'adapter.py',workspace)
    if profile in ('smp1','power1','battery1','float1','bl1','bl2','gpu1','gpu2','gpu3','kms1','kms2','kms3','kms4','kms5','kms6','kms7','kms8','kms9','kms10','kms11','kms12','kms13','kms14','kms15','kms16','kms17','kms18','kms19','kms20','kms21','kms22','cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3','mob1','data1','pwm1','hs1','hs3','wake1','wake2','idle11','idle10','idle9','idle8','idle7','idle6','idle5','idle4','idle3','idle2','idle1','wifi13','wifi12','wifi11','wifi10','wifi9','wifi8','wifi7','wifi6','wifi5','wifi4','wifi3','wifi2','wifi1','net2','net1','kms24','kms23'):
        run('python3',k/'adapter.py',workspace)
    print(profile,info['outer']['sha256'],flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('profile',choices=['ufs','ufs2','ufs3','ufs4','ufs5','ufs6','ufs8','ufs9','ufs10','ufs11','input1','pmic1','root1','smp1','power1','battery1','float1','bl1','bl2','gpu1','gpu2','gpu3','kms1','kms2','kms3','kms4','kms5','kms6','kms7','kms8','kms9','kms10','kms11','kms12','kms13','kms14','kms15','kms16','kms17','kms18','kms19','kms20','kms21','kms22','cold2','auto1','auto2','fast1','load1','live1','live2','key1','step1','step2','step3','max1','chg1','chg2','perf1','mob2','mob3','mob4','pm1','pm2','pwr3','aud1','aud2','aud3','mob1','data1','pwm1','hs1','hs3','wake1','wake2','idle11','idle10','idle9','idle8','idle7','idle6','idle5','idle4','idle3','idle2','idle1','wifi13','wifi12','wifi11','wifi10','wifi9','wifi8','wifi7','wifi6','wifi5','wifi4','wifi3','wifi2','wifi1','net2','net1','kms24','kms23','ufs7','wdt','p1','p2','p3','p4','p5','p6','p7','p8','thermal','smp'])
    p.add_argument('copy',choices=[1,2],type=int)
    a=p.parse_args()
    os.chdir(root)
    work=Path(tempfile.mkdtemp(dir=Path.home()/'.cache',prefix='g0345d-compact-'+a.profile+'-'))
    print(work,flush=True)
    assert a.profile=='pwr3'
    prepare(a.profile,work,a.copy)
