# Software Requirements Specification — Bus Simulator

**Sistem Adı:** MIL-STD-1553 & ARINC 429 Bus Simulator
**Doküman Amacı:** Bu dosya, projenin fonksiyonel ve fonksiyonel olmayan gereksinimlerini, geliştirme ve test ekiplerinin ortak referans alabileceği şekilde numaralandırılmış (`REQ-ID`) maddeler halinde tanımlar. Her gereksinim, bağımsız olarak doğrulanabilir/test edilebilir olacak şekilde yazılmıştır.

**Gereksinim dili:** "SHALL" (yapmalıdır) — zorunlu davranış. "SHOULD" (yapması beklenir) — tercih edilen ama kritik olmayan davranış.

---

## 1. Sistem Genel Bakış

Sistem, dört bağımsız süreçten oluşur; hepsi ortak bir UDP broadcast kanalı üzerinden JSON mesajlarıyla haberleşir:

| Bileşen | Kod adı | Rol |
|---|---|---|
| Remote Terminal | `rt_app` | BC'nin komutlarına cevap verir, yapılandırılabilir hata enjekte eder, kendini duyurur |
| Bus Controller | `bc_app` | RT'leri otomatik keşfeder, sırayla pollar, timeout tespit eder |
| ARINC 429 Transmitter | `a429_tx_app` | Periyodik olarak etiketli (labeled) veri kelimeleri yayınlar |
| Bus Monitor | `monitor_app` | Tüm trafiği pasif olarak izler, görselleştirir, hataları loglar |

---

## 2. Kapsam

### 2.1 Kapsam İçi
- MIL-STD-1553 COMMAND/STATUS/DATA word mesaj davranışının simülasyonu (gerçek bit yerleşimiyle).
- ARINC 429 32-bit word'ünün gerçek bit-doğru encode/decode'u.
- Yapılandırılabilir, olasılık tabanlı hata enjeksiyonu (her iki protokol için).
- RT'lerin kendini otomatik duyurması ve BC'nin bunları canlı keşfetmesi.
- SFML tabanlı, gerçek zamanlı görsel bus monitörü ve kalıcı hata loglama.

### 2.2 Kapsam Dışı (bilinçli sınırlamalar)
- Gerçek elektriksel sinyalleme (Manchester II, bipolar RZ), fiziksel hat hızları, senkronizasyon paternleri.
- MIL-STD-1553 Mode Code'ları, RT-RT transferi, Broadcast (RT adresi 31), T/R=0 (BC→RT veri transferi).
- ARINC 429 etiket bazlı mühendislik ölçekleme (BNR/BCD çözünürlük, birim).
- Komut↔cevap eşleştirmesi için transaction/sequence ID.
- Çoklu makine (ağ üzerinden) güvenilir çalışma — `bc_app`/`monitor_app` sadece `127.0.0.1`'e bağlanır.

---

## 3. Fonksiyonel Gereksinimler

### 3.1 Taşıma Katmanı (TRANSPORT)

| ID | Gereksinim |
|---|---|
| TRANSPORT-001 | Sistem, tüm bus trafiği için UDP broadcast (`255.255.255.255`) kullanmalıdır (SHALL), yapılandırılabilir bir port üzerinden (varsayılan 8080). |
| TRANSPORT-002 | Her düğüm (node), dinleme soketini yapılandırılmış bir yerel IP adresine bind etmelidir (SHALL). |
| TRANSPORT-003 | Sistem, `SO_REUSEADDR` ile aynı porta birden fazla sürecin aynı anda bind olabilmesini desteklemelidir (SHALL), böylece tüm düğümler tüm broadcast trafiğini alabilir. |
| TRANSPORT-004 | Mesaj alımı (receive), uygulamanın ana thread'inden ayrı, özel bir arka plan thread'inde gerçekleşmelidir (SHALL). |
| TRANSPORT-005 | Kapanış sırasında taşıma katmanı, dinleme thread'i hiç başlatılmamış olsa bile alttaki soketi tam olarak bir kez kapatmalıdır (SHALL). |
| TRANSPORT-006 | SIGINT veya SIGTERM alındığında, her konsol uygulaması ana döngüsünden çıkıp (zorla sonlandırılmak yerine) düzenli bir kapanış (dinlemeyi durdur, soketi kapat) gerçekleştirmelidir (SHALL). |

### 3.2 Remote Terminal (RT)

| ID | Gereksinim |
|---|---|
| RT-001 | RT, periyodik olarak (1 saniyede bir) kendi adresini, aktif subaddress'lerini ve güncel word count'unu içeren bir `RT_ANNOUNCE` mesajı broadcast etmelidir (SHALL). |
| RT-002 | RT, sadece kendi yapılandırılmış adresine eşleşen bir COMMAND'a cevap vermelidir (SHALL); farklı adrese giden komutları yok saymalıdır. |
| RT-003 | RT, sadece kendi `active_subaddresses` listesinde bulunan bir subaddress'e gelen komuta cevap vermelidir (SHALL); listede olmayan bir subaddress'e sessizce hiç cevap vermemelidir. |
| RT-004 | RT, geçerli bir komuta cevap vermeden önce yapılandırılmış `response_delay_ms` kadar beklemelidir (SHALL) (komut düşürülmediyse). |
| RT-005 | RT, geçerli bir komuta yapılandırılabilir bir olasılıkla (`drop_rate_percent`) hiç cevap vermemelidir (SHALL) — sinyal kaybı simülasyonu. |
| RT-006 | Düşürülmemiş her geçerli komut için RT, tam olarak bir STATUS word göndermelidir (SHALL). |
| RT-007 | RT, yapılandırılabilir bir olasılıkla (`status_error_rate_percent`) STATUS word'ün hata bitini set etmelidir (SHALL). |
| RT-008 | Alınan komutun T/R biti 1 ise, RT STATUS'tan sonra, komutta belirtilen sayıda DATA word'ü ek olarak göndermelidir (SHALL). |
| RT-009 | Çoklu-word bir transferdeki her DATA word'ü, hata enjeksiyonuna (payload/format bozulması) birbirinden bağımsız olarak tabi olmalıdır (SHALL) — aynı transferde bazı word'ler bozulup bazıları sağlam kalabilmelidir. |
| RT-010 | RT, yapılandırılabilir bir olasılıkla (`payload_error_rate_percent`) bir DATA word'ünün değerini bozup (`XOR 0xFFFF`) `parityError:true` ile işaretlemelidir (SHALL). |
| RT-011 | RT, yapılandırılabilir bir olasılıkla (`format_error_rate_percent`) bir DATA paketinin serileştirilmiş JSON'unu, **hiçbir alıcı tarafından parse edilemeyecek** şekilde bozmalıdır (SHALL). |
| RT-012 | RT'nin duyurduğu/kullandığı word count, her duyuruda yapılandırılmış `[word_count_min, word_count_max]` aralığından (1-32'ye clamplanmış) rastgele seçilmelidir (SHALL). |
| RT-013 | Yapılandırma doğrulaması, aralık dışı `word_count_min`/`word_count_max` değerlerini [1,32]'ye clamplamalı ve clamplama SONRASINDA `word_count_min <= word_count_max` garanti edilmelidir (SHALL). |
| RT-014 | Yapılandırma dosyası bulunamaz veya bozuksa, RT sonlanmak yerine belgelenmiş varsayılan değerlerle çalışmaya devam etmelidir (SHALL). |

### 3.3 Bus Controller (BC)

| ID | Gereksinim |
|---|---|
| BC-001 | BC, statik/önceden tanımlı bir RT listesine ihtiyaç duymamalıdır (SHALL); polling hedef listesini yalnızca alınan `RT_ANNOUNCE` mesajlarından oluşturmalıdır. |
| BC-002 | BC, bir `RT_ANNOUNCE` aldığında, duyuran RT'nin adresini, subaddress'ini (active_subaddresses'in ilk elemanı) ve word count'unu kaydetmeli/güncellemelidir (SHALL). |
| BC-003 | BC, "keşfedildi" mesajını sadece bir RT'nin ilk görülmesinde veya subaddress değişiminde loglamalıdır (SHALL) — sadece word count dalgalanmasında değil. |
| BC-004 | BC, bilinen her RT'yi sırayla (round-robin) pollamalı, o RT'nin adresine/subaddress'ine/son bilinen word count'una uygun bir COMMAND (T/R=1) göndermelidir (SHALL). |
| BC-005 | BC, her komuttan sonra, cevap gelip gelmediğini değerlendirmeden ve bir sonraki RT'yi pollamadan önce sabit bir süre (500ms) beklemelidir (SHALL). |
| BC-006 | BC, sadece **daha önce en az bir kez cevap vermiş** bir RT+subaddress çifti sessizleştiğinde timeout uyarısı vermelidir (SHALL) — hiç var olmayan/cevap vermemiş adresler için asla uyarı vermemelidir. |
| BC-007 | BC, bir RT'den gelen STATUS veya DATA mesajını (hata/parite bayrağı taşısa bile) timeout takibi açısından "canlılık kanıtı" olarak kabul etmelidir (SHALL). |
| BC-008 | BC, parite hatası bayrağı taşıyan bir DATA cevabını aldığında bunu açıkça raporlamalıdır (SHALL) — veriye sessizce güvenmemelidir. |
| BC-009 | BC, aldığı her STATUS mesajının hem busy hem error bayrağını göstermelidir (SHALL). |

### 3.4 ARINC 429 Transmitter (A429TX)

| ID | Gereksinim |
|---|---|
| A429TX-001 | Yapılandırılmış her ARINC 429 word'ü, yapılandırılmış `transmit_interval_ms` periyoduyla broadcast edilmelidir (SHALL). |
| A429TX-002 | Gönderilen word'ün veri değeri, yapılandırılmış `[min_value, max_value]` aralığında rastgele bir tam sayı olmalıdır (SHALL). |
| A429TX-003 | 32-bit word, gerçek ARINC 429 bit yerleşimine göre kodlanmalıdır (SHALL): 8-bit Label (gerçek konvansiyona uygun bit-ters-çevrilmiş), 2-bit SDI, 19-bit iki-tümleyen Data, 2-bit SSM, 1-bit tek (odd) parite. |
| A429TX-004 | Label yapılandırma değeri, gerçek dünya ARINC 429 dokümantasyon konvansiyonuna uygun şekilde **oktal rakamlar** olarak yorumlanmalıdır (SHALL); temsil edilebilir 8-bit aralığın (>0377 oktal) dışındaki değerler sessizce kesilmek yerine **reddedilmelidir**. |
| A429TX-005 | Verici, yapılandırılabilir bir olasılıkla (`ssm_fault_rate_percent`) normal-dışı bir SSM değeri (NO_COMPUTED_DATA / FUNCTIONAL_TEST / FAILURE_WARNING, rastgele seçilen) set etmelidir (SHALL). |
| A429TX-006 | Verici, yapılandırılabilir bir olasılıkla (`parity_error_rate_percent`), veri/label/SSM içeriğinden bağımsız olarak parite bitini bilerek bozmalıdır (SHALL). |
| A429TX-007 | `transmit_interval_ms` sıfır veya negatif yapılandırılırsa, verici busy-loop'a girmek yerine varsayılan bir değere (200ms) düşmelidir (SHALL). |

### 3.5 Bus Monitor (MON)

| ID | Gereksinim |
|---|---|
| MON-001 | Monitor, herhangi bir komut/veri göndermeden, bus trafiğini tamamen pasif olarak izlemelidir (SHALL). |
| MON-002 | Monitor, gözlemlenen her RT adresi ve her ARINC 429 Tx ID'si için ayrı bir LED ve durum satırı göstermelidir (SHALL). |
| MON-003 | Bir RT/Tx, kendisinden en az `OFFLINE_TIMEOUT_SECONDS` (5 saniye) boyunca trafik alınmadıysa offline (gri LED) olarak işaretlenmelidir (SHALL). |
| MON-004 | Bir hata durumu (parite uyuşmazlığı, SSM arızası, STATUS hata biti) gözlemlendiğinde, ilgili RT/Tx'in LED'i, sonraki paketler hatasız olsa bile en az `ERROR_LATCH_SECONDS` (3 saniye) kırmızı kalmalıdır (SHALL). |
| MON-005 | 1553 STATUS mesajları için Monitor, busy durumunu (MESGUL/READY) ve hata bayrağını birbirinden bağımsız olarak göstermelidir (SHALL). |
| MON-006 | Çoklu-word transferin parçası olan 1553 DATA mesajları için Monitor, word'ün sırasını ve toplam sayısını göstermelidir (SHALL) (örn. "Word 2/3"). |
| MON-007 | Monitor, ARINC 429 paritesini alınan ham word'den **kendisi yeniden hesaplayıp doğrulamalıdır** (SHALL) — göndericinin "bu bozuk" bayrağına güvenmemelidir. |
| MON-008 | Monitor, gözlemlenen her hata durumunu (zaman damgasıyla) kalıcı bir log dosyasına (`bus_errors.log`) eklemelidir (SHALL), ekrandaki gösterime ek olarak. Normal (hatasız) trafik bu dosyaya yazılmamalıdır (SHALL NOT). |
| MON-009 | Gerekli font yüklenemezse, Monitor metinsiz/kullanılamaz bir arayüzle devam etmek yerine net bir hata mesajıyla sonlanmalıdır (SHALL). |
| MON-010 | Monitor penceresi kapatıldığında, uygulama düzenli olarak sonlanmalı, alttaki taşıma katmanını durdurmalı ve log dosyasını flush etmelidir (SHALL). |

---

## 4. Yapılandırma Gereksinimleri (CFG)

| ID | Gereksinim |
|---|---|
| CFG-001 | RT ve ARINC 429 Tx uygulamaları, yapılandırma dosyası yolunu opsiyonel bir komut satırı argümanı olarak kabul etmelidir (SHALL); argüman verilmezse belgelenmiş varsayılan dosya adını kullanmalıdır. |
| CFG-002 | Bir yapılandırma dosyası bulunamazsa, okunamazsa veya geçersiz JSON içeriyorsa, uygulama çökmek yerine bir uyarı loglamalı ve belgelenmiş varsayılan değerlerle çalışmaya devam etmelidir (SHALL). |
| CFG-003 | Tüm olasılık tabanlı hata oranı parametreleri (`*_rate_percent`) 0.0-100.0 aralığında bir yüzde olarak yorumlanmalıdır (SHALL). |
| CFG-004 | `bc_app` ve `monitor_app`, yapılandırma dosyası kullanmamalıdır (SHALL NOT); bağlanacakları adres/port kaynak kodda sabittir (`127.0.0.1:8080`). |

---

## 5. Fonksiyonel Olmayan Gereksinimler (NFR)

| ID | Gereksinim |
|---|---|
| NFR-001 | Sistem, Windows üzerinde MSVC toolchain ile derlenebilmelidir (SHALL). Taşıma katmanı (UdpBus) kaynak kodunda POSIX desteği bulunur ancak Monitor GUI bileşeni Windows'a özeldir. |
| NFR-002 | `bc_app` ve `monitor_app` sabit bir yerel adrese (`127.0.0.1`) bağlanır; sistem şu anda birden fazla fiziksel makine arasında güvenilir çalışmayı desteklememektedir (bkz. Kapsam Dışı). |
| NFR-003 | Süreçler arası tüm iletişim, bir `"protocol"`/`"type"` ayırt edici alanı taşıyan JSON formatlı UDP datagramları kullanmalıdır (SHALL). |
| NFR-004 | Sistem, harici bağımlılıkları (SFML, nlohmann-json) CMake `FetchContent` ile otomatik indirmelidir (SHALL); manuel kurulum gerektirmemelidir. |
| NFR-005 | Derleme çıktıları (`build/`) sürüm kontrolüne dahil edilmemelidir (SHALL NOT). |

---

## 6. İzlenebilirlik (Traceability) — Gereksinim Grubu → Kaynak Dosya

| Gereksinim Grubu | İlgili Kaynak Dosya(lar) |
|---|---|
| TRANSPORT-* | `include/UdpBus.h`, `src/UdpBus.cpp` |
| RT-* | `src/rt_main.cpp`, `src/DataLinkLayer.h` |
| BC-* | `src/bc_main.cpp`, `src/DataLinkLayer.h` |
| A429TX-* | `src/a429_tx_app.cpp`, `src/Arinc429Layer.h` |
| MON-* | `src/monitor_main.cpp`, `src/Arinc429Layer.h` |
| CFG-* | Her uygulamanın `loadConfiguration()` fonksiyonu + ilgili `*.json` dosyaları |
| NFR-* | `CMakeLists.txt`, `Directory.Build.props`, `README.md` |

---

## 7. Doğrulama Notu

Bu gereksinimler, mevcut, çalışan ve test edilmiş bir implementasyonu tanımlar (bkz. `git log` — her önemli değişiklik gerçek çalıştırmayla doğrulanmıştır). Test mühendisi, her `REQ-ID` için bağımsız bir test senaryosu yazabilir; testin geçmesi, o gereksinimin karşılandığını, geçmemesi ise ya kodda ya da bu dokümanda bir tutarsızlık olduğunu gösterir.
