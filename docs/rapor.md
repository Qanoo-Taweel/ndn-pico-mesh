# Raspberry Pi Pico 2 W ile NDN Tabanlı Mesh Ağ

**Adlandırılmış Veri Ağı (NDN) İleticisinin Kısıtlı Kaynaklı Düğümlerde Tasarımı ve Gerçeklenmesi**

| Grup üyesi | Öğrenci numarası |
|---|---|
| Qunoo A K Taweel | `__________` |
| Zeynep Arıcan | `__________` |

> **Raporun durumu.** Tasarım, gerçekleme, birim testleri ve benzetim sonuçları tamamlanmıştır.
> **[DONANIM]** ile işaretli bölümler Pico 2 W kartlarında ölçülen değerlerle doldurulacaktır;
> o zamana kadar bu bölümlerde yalnızca yöntem ve boş tablolar yer alır. Benzetim sonuçları her
> yerde açıkça benzetim olarak belirtilmiştir ve donanım ölçümü olarak sunulmamaktadır.

## 1. Amaç

Raspberry Pi Pico 2 W üzerinde çalışan küçük bir NDN iletici (forwarder) geliştirdik ve bununla
5 düğümlü (azaltılmış kurulumda 4 düğümlü) çok atlamalı bir mesh ağ kurduk. Tüketici bir sensör
verisini adıyla ister, ara düğümler Interest paketini iletir ve Data paketini geri taşır. Gecikme,
başarı oranı, önbelleğin etkisi, iki iletim stratejisinin maliyeti ve düğüm arızası sonrası
toparlanma süresi ölçülmüştür.

## 2. Sistem mimarisi

### 2.1 Ağ kurulumu

Pico 2 W'nin CYW43439 radyosu aynı anda hem istasyon hem erişim noktası olamaz ve ad-hoc veya
802.11s modu yoktur; bu nedenle mesh NDN katmanında kurulmuştur. Tüm kartlar tek bir 2,4 GHz
erişim noktasına istasyon olarak bağlanır. Her NDN paketi, NDN çok noktaya yayın grubuna
(224.0.23.170, port 56363) bir UDP datagramı olarak gönderilir. Çok noktaya yayını iletmeyen
erişim noktaları için derleme zamanı seçeneğiyle aynı portta UDP yayınına (broadcast) geçilebilir.

Bu ağda her düğüm diğer tüm düğümleri duyar. Çok atlamalı yapı bir **komşu filtresi** ile elde
edilir: her düğüm yalnızca topoloji dizesinde tanımlı komşularından gelen çerçeveleri kabul eder,
diğerlerini sessizce düşürür. Referans topoloji `A-B, A-C, B-D, C-D, D-E` şeklindedir (ödevdeki
Şekil 1); E, A'ya iki ayrı yol üzerinden (B veya C) üç atlamada ulaşır. Topolojiyi değiştirmek
için kod değişikliği gerekmez, yalnızca `TOPOLOGY` dizesi değiştirilir.

### 2.2 Bağlantı çerçevesi

Komşuya göre filtreleme için alıcının çerçeveyi kimin gönderdiğini bilmesi gerekir. IP adresleri
DHCP ile atandığı için kaynak IP adresi bu iş için uygun değildir. Bu nedenle her NDN paketi, iki
adet bir baytlık başlık alanı içeren bir NDNLPv2 `LpPacket` (tip 0x64) içine yerleştirilir; paket
`Fragment` (0x50) alanında taşınır:

| Alan | TLV tipi | Anlamı |
|---|---|---|
| SenderId | 0x0380 (896) | gönderen düğümün kimliği ('A' … 'E') |
| DestId | 0x0384 (900) | 0 = tüm komşular, aksi hâlde çerçeveyi işlemesi gereken tek düğüm |
| Fragment | 0x50 | Interest veya Data TLV'si |

Her iki tip numarası da NDNLPv2'nin 800–959 aralığındadır ve en düşük iki biti 00'dır; NDNLPv2 bu
alanları "tanınmıyorsa yok sayılabilir" olarak tanımlar, dolayısıyla standart NDN yazılımları
çerçeveyi yine de çözebilir. DestId, kendi kendine öğrenme stratejisinin ortak kanal üzerinden
tek bir sonraki atlamaya gönderim yapmasını sağlar. LpPacket içermeyen düz Interest/Data
paketleri de çözücü tarafından kabul edilir.

### 2.3 Yazılım bileşenleri

| Bileşen | Dosyalar | Açıklama |
|---|---|---|
| Yüz (face) | `ndn_node.ino` | WiFiUDP soketi (çok noktaya yayın veya yayın) + iletici içindeki komşu filtresi |
| Paket katmanı | `tlv.*`, `packet.*`, `sha256.*` | TLV kodlayıcı/çözücü, Name, Interest, Data, LpPacket |
| İletici | `tables.*`, `forwarder.*` | PIT, FIB, CS, Dead Nonce List, gönderim kuyruğu, stratejiler |
| Uygulamalar | `apps.*` | sıcaklık üreticisi ve periyodik tüketici |
| Kayıt | `Forwarder::log` | USB seri port üzerinden her olay için zaman damgalı bir CSV satırı |

Tüm iletim kodu küçük bir `Platform` arayüzüne göre yazılmıştır (zaman, rastgele sayı, çerçeve
gönderme, kayıt satırı yazma, boş yığın). Pico yazılımı bu arayüzü `time_us_64()`, donanım
rastgele sayı üreteci, WiFiUDP ve `Serial` ile; bilgisayar programları ise benzetilmiş bir saat veya
POSIX soketleriyle gerçekler. Böylece aynı kaynak dosyalar hem kart hem bilgisayar için derlenir
ve iletici, kartlar elimize ulaşmadan önce test edilebilmiştir.

### 2.4 Adlandırma

Adlar `/mesh/<düğüm>/<hizmet>/<sıra-no>` biçimindedir. A düğümü `/mesh/A/temp/<sıra-no>`
adı altında RP2350'nin dahili sıcaklığını (`analogReadTemp()`, iki ondalık basamak,
FreshnessPeriod 2 s), `/mesh/A/ping/<sıra-no>` adı altında ise `pong` metnini sunar.

## 3. Paket katmanı

Interest ve Data paketleri NDN Paket Biçimi v0.3'e uygundur. Ek A'daki alt küme gerçeklenmiştir:
Interest için Name/GenericNameComponent, CanBePrefix, MustBeFresh, Nonce (4 bayt),
InterestLifetime, HopLimit (1 bayt); Data için MetaInfo/FreshnessPeriod, Content,
SignatureInfo/SignatureType ve SignatureValue. Data paketleri **DigestSha256** (SignatureType 0)
ile imzalanır; alıcı özeti yeniden hesaplar ve özeti tutmayan Data paketlerini düşürür.
VAR-NUMBER tip ve uzunlukları en kısa kodlamayla yazılır; NonNegativeInteger değerleri 1, 2, 4
veya 8 bayttır. Bilinmeyen kritik olmayan alanlar atlanır, bilinmeyen kritik alanlar ise
belirtimde istendiği gibi paketin reddedilmesine yol açar. Kodlayıcı hiçbir zaman tamponunun
dışına yazmaz; taşma durumunda hata bildirir. Bir birim testi, kodlayıcı çıktısını elle
doğrulanmış baytlarla karşılaştırır.

## 4. İletici

### 4.1 Tablolar

Tüm tablolar boyutları `ndn_config.h` içinde belirlenen statik dizilerdir; çalışma sırasında
`new`/`malloc` ile bellek ayrılmaz (G3).

| Tablo | Kayıt sayısı | RP2350'de boyut (bayt) | Değiştirme politikası |
|---|---|---|---|
| PIT | 32 (her biri en fazla 4 alt akış kaydı) | 5 504 | doluyken yeni Interest düşürülür |
| FIB | 16 | 1 920 | en eski öğrenilmiş kayıt |
| CS | 16 (en fazla 320 baytlık paketler) | 6 976 | en uzun süre kullanılmayan (LRU) |
| Dead Nonce List | 64 | 1 028 | halka tampon, 6 s ömür |
| Gönderim kuyruğu | 24 | ≈ 8 100 | — |
| **İletici nesnesinin toplamı** | | **24 024** | |

Boyutlar, Arduino-Pico çekirdeğinin ARM GCC derleyicisiyle `sizeof` kullanılarak elde
edilmiştir. Derleyiciye göre yazılımın tamamı (Wi-Fi sürücüsü ve lwIP dahil) 524 288 baytlık
SRAM'in 102 536 baytını statik veri için, flash belleğin ise 357 112 baytını kullanır.

### 4.2 Interest işleme

1. **HopLimit (G4):** HopLimit değeri 0 olarak gelen Interest düşürülür; aksi hâlde değer bir
   azaltılır. HopLimit değeri 0'a inen bir Interest yerel CS veya üretici tarafından
   yanıtlanabilir ama iletilmez. Tüketiciler HopLimit 8 ile başlar.
2. **Tekrar bastırma (G4):** aynı ad ve Nonce bir PIT kaydında veya Dead Nonce List'te zaten
   varsa Interest düşürülür. Yayın ortamında bu sürekli yaşanır: D bir Interest'i taşkınla
   gönderdiğinde B ve C onu iletir, D de onların kopyalarını tekrar duyar.
3. **İçerik deposu (CS):** isabet olursa önbellekteki Data isteyen komşuya geri gönderilir.
4. **PIT:** aynı adla bir kayıt zaten varsa yeni alt akış eklenir ve Interest yeniden
   iletilmez (birleştirme). Aynı alt akıştan yeni Nonce ile gelen Interest yeniden gönderim
   olarak kabul edilir ve tekrar iletilir.
5. **Yerel üretici:** kayıtlı bir önek eşleşirse Data'yı uygulama üretir.
6. **Strateji** Interest'in nereye gönderileceğine karar verir (4.4).

### 4.3 Data işleme

Data önce PIT ile karşılaştırılır. **PIT'te karşılığı olmayan Data düşürülür ve önbelleğe
alınmaz (G5).** Aksi hâlde CS'e kaydedilir, eşleşen tüm PIT kayıtları tüketilir, Nonce değerleri
Dead Nonce List'e taşınır ve Data geri gönderilir: tek bir alt akış komşusu varsa ona adreslenir,
birden fazla komşu bekliyorsa yayınlanır. Gönderim kuyruğunda aynı ad için bekleyen bir Interest
varsa iptal edilir.

### 4.4 Stratejiler

* **Taşkın (flooding):** her Interest tüm komşulara gönderilir (DestId 0). Döngüler ve
  tekrarlar Nonce denetimiyle ayıklanır.
* **Kendi kendine öğrenme** (Shi ve diğ., 2017): X komşusundan Data geldiğinde, adın son bileşeni
  çıkarılmış hâli (ör. `/mesh/A/temp`) için FIB kaydı X olarak ayarlanır. Bu önek altındaki
  sonraki Interest'ler yalnızca X'e gönderilir. Her FIB kaydı için TCP'deki gibi düzgünleştirilmiş
  RTT ve RTT değişimi tutulur. srtt + 4·rttvar + 50 ms (en az 250 ms) içinde Data gelmezse yol
  silinir ve Interest yeni bir Nonce ile yeniden taşkınla gönderilir. Yeni Nonce gereklidir; aksi
  hâlde eski Nonce'u daha önce görmüş komşular, Data önbelleklerinde olsa bile yeniden denemeyi
  tekrar olarak düşürür. Bu yeniden deneme aynı zamanda arıza toparlanma mekanizmasıdır (G7):
  sonraki atlama devre dışı kaldığında yanıtlanmayan ilk Interest bir taşkını tetikler, Data diğer
  yoldan geri gelir ve FIB yeni sonraki atlamayı öğrenir.

### 4.5 Çakışmaların azaltılması

Tüketicinin kendi ilk Interest'i dışındaki her gönderim, 5–50 ms arasında düzgün dağılımlı
rastgele bir süre geciktirilir (G6). Bu, aynı çerçeveyi aynı anda alan düğümlerin yeniden
yayınlarını zamana yayar; bedeli ise gönderim başına ortalama 27,5 ms ek gecikmedir.

### 4.6 Kayıt

Her olay `t_ms,node,event,pkt,name,peer,nonce,info` biçiminde yazdırılır (G8): gönderilen
(`TX`) ve alınan (`RX`) paketler, nedeniyle birlikte düşürmeler, önbellek isabetleri, PIT ve FIB
değişiklikleri, tüketici sonuçları (mikrosaniye cinsinden RTT ile `SAT`, `TIMEOUT`) ve her 10
saniyede tablo doluluğu, en yüksek doluluk, boş yığın ve sayaçları içeren bir `STAT` satırı.
Analiz betikleri bu kayıtları doğrudan okur.

## 5. Test yöntemi

* **Birim testleri** (`tests/test_core.cpp`, 48 denetim): bilinen baytlara karşı TLV ve ad
  kodlaması, Interest/Data gidiş-dönüş kodlaması, bozulmuş imza, SHA-256 test vektörü, komşu
  filtresi, HopLimit, yinelenen Nonce, istenmemiş Data, CS isabeti, PIT birleştirme ve zaman aşımı,
  kendi kendine öğrenme, diğer komşuya geçiş, tablo sınırları ve bir üretici–tüketici alışverişi.
* **Benzetici** (`host/sim_main.cpp`): beş düğüm, gerçek iletici kodunu 0,25 ms çözünürlüklü bir
  saatle tek bir süreç içinde çalıştırır. Ortak Wi-Fi kanalı bir yayın ortamı olarak modellenir:
  her çerçeve diğer tüm düğümlere 1,5 ms + ortalaması 1 ms olan üstel bir gecikmeyle ulaşır ve her
  kopya %1 olasılıkla kaybolur. Çakışmalar, Wi-Fi çok noktaya yayın hızı ve Pico'nun işlem süresi
  **modellenmemiştir**.
* **Bilgisayar ağ testi** (`host/udp_node.cpp`): beş süreç, işletim sisteminin ağ yığını
  üzerinden 224.0.23.170:56363 adresine gerçek UDP çok noktaya yayın paketleri gönderir; aynı arıza
  senaryosu bu kurulumda da çalıştırılmıştır.
* **Donanım [DONANIM]:** README'deki yöntemlerle beş Pico 2 W kartı.

## 6. Sonuçlar

### 6.1 Benzetim sonuçları

Bu alt bölümdeki tüm değerler benzeticiden alınmıştır (`tools/run_sim_experiments.sh`, ham
kayıtlar `results/sim/` altında).

**RTT ve karşılanma oranı** (her seferinde tek tüketici, 500 ms aralıkla 150 Interest):

| Atlama | Tüketici | Karşılanan | Ortalama (ms) | Ortanca (ms) | %95'lik (ms) |
|---|---|---|---|---|---|
| 1 | B | 150 / 150 (%100) | 45,5 | 35,3 | 54,5 |
| 2 | D | 150 / 150 (%100) | 100,8 | 93,9 | 128,4 |
| 3 | E | 147 / 150 (%98) | 162,9 | 152,3 | 311,4 |

![Atlama sayısına göre RTT](figures/rtt_cdf.png)

Her ek atlama yaklaşık 60 ms ekler. Bunun büyük kısmı rastgele yeniden yayın gecikmesinden
kaynaklanır (atlama başına iki gönderim, her biri ortalama 27,5 ms); modeldeki kanal gecikmesi
yalnızca birkaç milisaniyedir. Uzun kuyruk (Interest'lerin yaklaşık %5'i 250 ms'nin üzerinde),
bir atlamada kaybolup kendi kendine öğrenme stratejisinin yeniden denemesiyle kurtarılan
Interest veya Data paketlerinden oluşur.

**İçerik deposu (CS).** D `/mesh/A/temp/<sıra-no>` adlarını ister, E de aynı adları 3 saniye
sonra istemeye başlar (her biri 200 Interest):

| CS | E'de ortalama RTT (ms) | Karşılanan Interest başına gönderilen çerçeve | Üretici A'ya ulaşan Interest |
|---|---|---|---|
| kapalı | 165,7 | 5,42 | 434 |
| açık | 35,4 | 3,12 | 200 |

CS açıkken E'nin Interest'leri bir atlama ötedeki D'nin önbelleğinden yanıtlanır; böylece E'nin
RTT'si tek atlama değerine düşer ve üretici her adı yalnızca bir kez alır.

**Taşkın ve kendi kendine öğrenme** (tüketici E, 300 Interest):

| Strateji | Karşılanan | Gönderilen çerçeve | Karşılanan Interest başına gönderilen çerçeve | Alınan çerçeve | Düşürülen yinelenen Interest |
|---|---|---|---|---|---|
| Taşkın | %94,3 | 2 059 | 7,28 | 3 213 | 1 171 |
| Kendi kendine öğrenme | %100 | 1 894 | 6,31 | 1 941 | 32 |

![Ağ yükü](figures/transmissions.png)

Bu küçük topolojide gönderilen çerçevelerdeki kazanç sınırlıdır (%13), çünkü taşkının yalnızca
bir fazla dalı vardır (hem B hem C iletir). Alınan ve işlenen çerçevelerdeki kazanç ise çok daha
büyüktür (%40), çünkü taşkınla gönderilen her çerçeveyi tüm komşular duyar ve çoğunu tekrar olarak
atar. Bizim gerçeklememizde taşkının başarı oranı daha düşüktür, çünkü taşkın stratejisinde
yeniden deneme yoktur: kaybolan bir Data çerçevesi her zaman zaman aşımına dönüşür, kendi kendine
öğrenme ise yeniden taşkınla bunu kurtarır.

**Arıza sonrası toparlanma.** Tüketici E her 200 ms'de bir Interest gönderir; t = 60 s anında
D'nin o sırada sonraki atlama olarak kullandığı düğüm (B veya C) kapatılır. Toparlanma süresi =
arızadan, arızadan sonra gönderilen bir Interest için gelen ilk Data'ya kadar geçen süre.

| Strateji | Deneme | Toparlanma süresi (ms) | Arıza sonrası zaman aşımı |
|---|---|---|---|
| Kendi kendine öğrenme | 10 | ortalama 405, en az 304, en çok 551 | toplam 3 |
| Taşkın | 3 | 150–205 | (onarılacak yol yok) |

![Arıza toparlanması](figures/failover.png)

Kendi kendine öğrenmenin toparlanma süresi kabaca bir yeniden deneme zaman aşımı artı bir
üç atlamalı RTT kadardır. Taşkın her zaman iki yolu da kullandığı için onarılacak bir şey yoktur.

**Kararlılık ve bellek.** 10 dakikalık bir çalıştırmada (E, saniyede bir Interest) 599
Interest'in 597'si karşılanmıştır (%99,7). En yüksek tablo doluluğu: PIT 2 / 32, FIB 1 / 16, CS
16 / 16 (LRU değiştirme etkin), gönderim kuyruğu 2 / 24. Hiçbir tablo taşmamıştır.

### 6.2 Donanım sonuçları [DONANIM]

Kart kayıtlarından doldurulacaktır (`python3 tools/analyze.py …`, bkz. README).

| Ölçüm | Sonuç |
|---|---|
| RTT 1 atlama: ortalama / ortanca / %95'lik (ms) | |
| RTT 2 atlama: ortalama / ortanca / %95'lik (ms) | |
| RTT 3 atlama: ortalama / ortanca / %95'lik (ms) | |
| Atlama sayısına göre karşılanma oranı | |
| CS açık ve kapalı: E'de RTT, Interest başına çerçeve | |
| Taşkın ve öğrenme: gönderilen / alınan çerçeve | |
| B (veya C) kapatıldıktan sonra toparlanma süresi | |
| Boş yığın (en düşük) ve tablo en yüksek doluluğu | |
| 10 dakikalık çalıştırma: karşılanan / gönderilen | |

**Benzetimle karşılaştırma:** ölçümlerden sonra yazılacaktır (beklenen farklar: Wi-Fi çok
noktaya yayını erişim noktası üzerinden düşük temel hızda gönderildiği için atlama başına gecikme
ve kayıp büyük olasılıkla modeldekinden yüksek olacaktır).

## 7. Karşılaşılan sorunlar ve tasarım kararları

* **Göndereni tanımak.** UDP kaynak adresleri DHCP ile değiştiği için komşu filtresi bunun
  yerine bir NDNLPv2 başlık alanında taşınan düğüm kimliğini kullanır.
* **Yayın kanalında tekil gönderim.** Kendi kendine öğrenme tek bir komşuya gönderim gerektirir;
  DestId alanı, diğer düğümlerin IP adreslerine gerek kalmadan çerçeveyi yok saymasını sağlar.
* **Aynı Nonce ile yeniden deneme başarısız oldu.** Arıza toparlanmasının ilk sürümü Interest'i
  özgün Nonce ile yeniden taşkınla gönderiyordu. Onu daha önce görmüş düğümler, Data önbelleklerinde
  olsa bile yeniden denemeyi tekrar olarak düşürüyordu. Yeniden deneme için yeni bir Nonce
  kullanılarak sorun çözüldü.
* **Gereksiz yeniden denemeler.** Sabit bir yeniden deneme süresi çok erken tetikleniyordu, çünkü
  5–50 ms'lik rastgele gecikmeler RTT'yi çok değişken yapar. Uyarlanabilir bir süre
  (srtt + 4·rttvar) gereksiz taşkınları azalttı.
* **RP2350 için NDN kütüphanesi yok.** NDNph'nin Arduino sürümü (esp8266ndn) RP2040/RP2350'yi
  desteklemediğinden kendi TLV kodlayıcı/çözücümüzü ve SHA-256 gerçeklememizi yazdık.
* **Kartsız test.** İleticiyi Arduino'dan bağımsız tutmak, onu önce bilgisayarda geliştirip test
  etmemizi sağladı; kart yazılımı yalnızca Wi-Fi, UDP, sensör ve seri portu ekler.

## 8. Grup içi iş bölümü [DOLDURULACAK]

| Üye | Yapılan iş |
|---|---|
| Qunoo A K Taweel | |
| Zeynep Arıcan | |

## 9. Kullanılan kod, kütüphane ve araçlar

* Earle F. Philhower III'ün **Arduino-Pico** çekirdeği (WiFi, WiFiUDP, lwIP, `analogReadTemp`,
  `rp2040.getFreeHeap`, `rp2040.hwrand32`); Arduino IDE / arduino-cli ile.
* Bilgisayar programları için **CMake** ve **GCC**; **Python 3** ile **matplotlib** (grafikler) ve
  **pyserial** (seri port kaydı).
* Kablo biçimi için **NDN Paket Biçimi v0.3** ve **NDNLPv2** belirtimleri.
* Geliştirme sürecinde yardım için yapay zekâ asistanı **Claude** (Anthropic) kullanılmıştır.
* Hiçbir NDN kütüphanesi kullanılmamıştır. TLV kodlayıcı/çözücü, SHA-256, PIT, FIB, CS ve
  stratejiler kendi kodumuzdur.

## 10. Kaynaklar

1. L. Zhang ve diğ., "Named Data Networking," ACM SIGCOMM CCR, 44(3), 2014.
2. V. Jacobson ve diğ., "Networking Named Content," ACM CoNEXT, 2009.
3. J. Shi, E. Newberry, B. Zhang, "On Broadcast-based Self-Learning in Named Data Networking," IFIP Networking, 2017.
4. NDN Packet Format Specification v0.3, https://docs.named-data.net/NDN-packet-spec/current
5. NDNLPv2, https://redmine.named-data.net/projects/nfd/wiki/NDNLPv2
6. Arduino-Pico belgeleri, https://arduino-pico.readthedocs.io
7. Raspberry Pi Pico serisi belgeleri, https://www.raspberrypi.com/documentation/microcontrollers/pico-series.html
