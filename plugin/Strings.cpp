#include "Strings.h"

namespace dbl::plugin
{
namespace
{
struct Entry
{
    std::string_view key;
    const char* text[3]; // EN, RU, ES (UTF-8)
};

// clang-format off
constexpr Entry kEntries[] = {
    { "title", { "DOUBLE GENERATOR", "DOUBLE GENERATOR", "DOUBLE GENERATOR" } },

    { "group.generation", { "Generation", "Генерация", "Generación" } },
    { "group.slicing", { "Slicing", "Нарезка", "Segmentación" } },
    { "group.variation", { "Variation", "Вариации", "Variación" } },
    { "group.output", { "Output", "Выход", "Salida" } },

    { "routing.single", { "One double", "Один дабл", "Un doble" } },
    { "routing.dual", { "Two doubles", "Два дабла", "Dos dobles" } },
    { "routing.hint", {
        "Single outputs just the double. Dual mixes the original with two doubles.",
        "«Один» выводит только дабл. «Два» смешивает оригинал с двумя даблами.",
        "Simple saca solo el doble. Doble mezcla el original con dos voces dobladas." } },
    { "routing.panL", { "Pan L", "Панорама Л", "Pan. izq." } },
    { "routing.panR", { "Pan R", "Панорама П", "Pan. der." } },
    { "routing.link", { "Mirror double pans", "Зеркально для даблов", "Panoramas en espejo" } },
    { "routing.dryGain", { "Original", "Оригинал", "Original" } },
    { "routing.mute", { "Mute", "Выкл.", "Silencio" } },
    { "help.routing", {
        "Show one or two doubles alongside the original. One double leaves the original and the first double in the mix.",
        "Показывает один или два дабла. В режиме одного дабла в миксе остаются оригинал и первый дабл.",
        "Muestra uno o dos dobles. Con un doble, la mezcla conserva el original y el primer doble." } },
    { "help.panL", {
        "Pan the left double from 0 (centre) to 100 (far left).",
        "Панорама левого дабла: от 0 (центр) до 100 (крайняя левая позиция).",
        "Panorámica del doble izquierdo: de 0 (centro) a 100 (extremo izquierdo)." } },
    { "help.panR", {
        "Pan the right double from 0 (centre) to 100 (far right).",
        "Панорама правого дабла: от 0 (центр) до 100 (крайняя правая позиция).",
        "Panorámica del doble derecho: de 0 (centro) a 100 (extremo derecho)." } },
    { "help.panLink", {
        "Mirror only the two double pans. Moving either pan moves its partner in the opposite direction.",
        "Зеркально связывает только панорамы даблов. При изменении любой из них другая движется в обратную сторону.",
        "Vincula solo las panorámicas de los dobles. Al mover una, la otra se mueve en sentido contrario." } },
    { "help.dryGain", {
        "Original level in the Dual mix. At −60 dB the original is fully muted; +6 dB is the maximum.",
        "Уровень оригинала в режиме «Два». При −60 дБ оригинал полностью выключен; максимум +6 дБ.",
        "Nivel del original en la mezcla Doble. A −60 dB queda silenciado por completo; el máximo es +6 dB." } },

    { "tracks.channel", { "Channel", "Канал", "Canal" } },
    { "tracks.dry", { "Original", "Оригинал", "Original" } },
    { "tracks.one", { "Double 1", "Дабл 1", "Doble 1" } },
    { "tracks.two", { "Double 2", "Дабл 2", "Doble 2" } },
    { "tracks.clean", { "Unprocessed", "Без эффектов", "Sin efectos" } },
    { "tracks.shifted", { "Pitch shifted", "Сдвиг высоты", "Tono ajustado" } },
    { "tracks.pitch", { "Pitch", "Полутоны", "Semitonos" } },
    { "tracks.fine", { "Fine", "Центы", "Cents" } },
    { "tracks.mute", { "Mute", "Заглушить", "Silenciar" } },
    { "tracks.solo", { "Solo", "Соло", "Solo" } },
    { "tracks.pan", { "Pan", "Панорама", "Panorama" } },
    { "tracks.panShort", { "Pan", "Пан.", "Pan." } },
    { "tracks.level", { "Level", "Уровень", "Nivel" } },
    { "tracks.centre", { "Centre", "Центр", "Centro" } },
    { "tracks.left", { "L", "Л", "I" } },
    { "tracks.mid", { "C", "Ц", "C" } },
    { "tracks.right", { "R", "П", "D" } },
    { "help.tracks.clean", {
        "The original uses only its fixed pitch shift, with no random pitch or timing changes.",
        "Для оригинала действует только заданный сдвиг высоты, без случайных изменений высоты и тайминга.",
        "El original solo usa su ajuste fijo de tono, sin cambios aleatorios de tono ni de tiempo." } },
    { "help.tracks.pitch", {
        "Semitones and cents add together. Pitch spread adds to this shift on doubles only. Double-click to reset.",
        "Полутоны и центы складываются. Разброс тона добавляется только к даблам. Двойной щелчок сбрасывает значение.",
        "Semitonos y cents se suman. La variación se añade solo en los dobles. Doble clic para restablecer." } },
    { "help.tracks.pan", {
        "Enter −100 to +100, or a direction such as L75 or 75 R. Double-click the slider to reset this channel’s pan.",
        "Введите от −100 до +100, например 75 Л или R75. Двойной щелчок по ползунку возвращает исходную панораму канала.",
        "Escriba de −100 a +100, p. ej. 75 I o D75. Haga doble clic en el deslizador para restablecer el panorama del canal." } },
    { "help.tracks.level", {
        "100% = 0 dB. Enter % or dB; 0% or −inf is silence, +6 dB is maximum. Double-click the slider to reset this level.",
        "100% = 0 дБ. Введите % или дБ; 0% или −inf — тишина, максимум +6 дБ. Двойной щелчок возвращает исходный уровень канала.",
        "100% = 0 dB. Escriba % o dB; 0% o −inf es silencio, máximo +6 dB. Doble clic en el deslizador para restablecer el nivel." } },
    { "help.tracks.units", {
        "Display all three levels in percent or dB. Changing units leaves the mix unchanged.",
        "Показать уровни всех каналов в процентах или децибелах. Переключение единиц не меняет микс.",
        "Muestra los niveles en porcentaje o dB. Cambiar la unidad no altera la mezcla." } },
    { "help.tracks.mute", {
        "Silence or restore this channel, keeping its level and pan.",
        "Заглушить или вернуть канал, сохранив его уровень и панораму.",
        "Silencia o recupera el canal sin cambiar su nivel ni su panorama." } },
    { "help.tracks.solo", {
        "Hear only the visible channels with Solo on. Mute still silences a soloed channel.",
        "Слышны только видимые каналы с включённым соло. Заглушение действует и в режиме соло.",
        "Escucha solo los canales visibles con Solo activado. Silenciar tiene prioridad sobre Solo." } },
    { "help.tracks.output", {
        "Channel levels add together. Output adjusts the entire mix after summing; turn it down to leave headroom.",
        "Уровни каналов складываются. Выход регулирует всю смесь после сложения; убавьте его, чтобы оставить запас.",
        "Los niveles de los canales se suman. Salida ajusta la mezcla completa; bájela para dejar margen." } },

    { "knob.timing", { "Timing", "Тайминг", "Desfase máx." } },
    { "help.timing", {
        "Maximum time shift of the double against the original. 10–20 ms is tight, 25–40 ms sounds like a natural "
        "double, above 50 ms it gets sloppy or sounds like an echo.",
        "Максимальный сдвиг дабла по времени относительно оригинала. 10–20 мс — плотно, 25–40 мс — естественный "
        "дабл, больше 50 мс — небрежно, похоже на эхо.",
        "Desfase máximo del doble respecto al original. 10–20 ms suena ajustado, 25–40 ms como un doble natural; "
         "por encima de 50 ms suena descuidado o a eco." } },
    { "help.timing.dual", {
        "Maximum timing shift for each double relative to the original. Dual caps each target at 30 ms.",
        "Максимальный сдвиг каждого дабла относительно оригинала. В режиме «Два» цель каждого дабла ограничена 30 мс.",
        "Desfase máximo de cada doble respecto al original. En modo Doble, cada objetivo se limita a 30 ms." } },

    { "knob.minOffset", { "Min offset", "Мин. сдвиг", "Desfase mín." } },
    { "help.minOffset", {
        "Smallest shift inside a phrase: keeps the double away from the original so the two never sum into a "
        "phaser sound. 8–15 ms is typical; 0 allows the phaser. Above Timing, Timing is used.",
        "Минимальный сдвиг внутри фразы: держит дабл подальше от оригинала, чтобы при сложении не было фейзера. "
        "Обычно 8–15 мс; при 0 фейзер возможен. Если больше тайминга, берётся тайминг.",
        "Desfase mínimo en la frase: mantiene el doble separado del original para que al sumarse no suene a "
        "phaser. Típico 8–15 ms; con 0 hay phaser. Si supera el Desfase máx., se usa el Desfase máx." } },

    { "knob.variation", { "Variation", "Разброс", "Variación" } },
    { "help.variation", {
        "How differently each syllable is shifted. Low: the whole phrase moves together, like one shifted take. "
        "High: every syllable lands on its own, looser and more human. Typical 40–70 %.",
        "Насколько по-разному сдвигаются слоги. Меньше — вся фраза сдвинута одинаково, как один смещённый дубль. "
        "Больше — каждый слог сам по себе, живее и свободнее. Обычно 40–70 %.",
        "Cuánto cambia el desfase de una sílaba a otra. Bajo: toda la frase se mueve junta, como una toma "
        "desplazada. Alto: cada sílaba va por su lado, más suelto y humano. Típico 40–70 %." } },

    { "knob.stretchLimit", { "Stretch", "Растяжение", "Estiramiento" } },
    { "help.stretchLimit", {
        "Maximum speed change used to move from one shift to the next. Low sounds cleanest but the shift changes "
        "slowly; high follows faster but adds stretching artifacts. Typical 8–15 %.",
        "Максимальное ускорение или замедление при переходе к новому сдвигу. Меньше — чище звук, но сдвиг "
        "меняется медленно; больше — быстрее, но больше артефактов. Обычно 8–15 %.",
        "Cambio máximo de velocidad para pasar de un desfase a otro. Bajo suena más limpio pero el desfase cambia "
        "despacio; alto reacciona antes pero con más artefactos. Típico 8–15 %." } },

    { "knob.sensitivity", { "Sensitivity", "Чувствит.", "Sensibilidad" } },
    { "help.sensitivity", {
        "How readily new syllables are detected. Low: only clear attacks start a segment, pieces are longer. "
        "High: more, smaller segments; too high splits inside words. Typical 40–60 %.",
        "Насколько легко находятся новые слоги. Меньше — только чёткие атаки, куски длиннее. Больше — куски "
        "мельче; если слишком высоко, режет внутри слов. Обычно 40–60 %.",
        "Con qué facilidad se detectan nuevas sílabas. Baja: solo ataques claros, trozos más largos. Alta: más "
        "trozos pequeños; demasiado alta corta dentro de las palabras. Típico 40–60 %." } },

    { "knob.minSegment", { "Min segment", "Мин. сегмент", "Segmento mín." } },
    { "help.minSegment", {
        "Shortest allowed piece between syllable boundaries. Lower suits fast rap and short syllables; higher "
        "keeps longer pieces together and sounds smoother. Typical 60–120 ms.",
        "Самый короткий кусок между границами слогов. Меньше — для быстрого рэпа и коротких слогов; больше — "
        "длинные куски, ровнее звучание. Обычно 60–120 мс.",
        "Trozo más corto permitido entre límites de sílabas. Menos para rap rápido y sílabas cortas; más mantiene "
        "trozos largos y un sonido más suave. Típico 60–120 ms." } },

    { "knob.silenceThreshold", { "Silence gate", "Порог тишины", "Umbral silencio" } },
    { "help.silenceThreshold", {
        "Level below which the signal counts as a pause; in pauses the shift returns to zero. Raise it for noisy "
        "recordings, lower it for quiet, soft singing. Typical −55…−40 dB.",
        "Уровень, ниже которого сигнал считается паузой; в паузах сдвиг возвращается к нулю. Поднимите для шумной "
        "записи, опустите для тихого пения. Обычно −55…−40 дБ.",
        "Nivel por debajo del cual la señal cuenta como pausa; en las pausas el desfase vuelve a cero. Súbalo en "
        "grabaciones con ruido, bájelo para voces suaves. Típico −55…−40 dB." } },

    { "knob.pitchVar", { "Pitch spread", "Разброс тона", "Var. tono" } },
    { "help.pitchVar", {
        "Random pitch in cents adds to each double’s fixed shift. The original is never randomized. Typical: 8–15 cents.",
        "Случайный сдвиг в центах добавляется к заданному сдвигу даблов. На оригинал не влияет. Обычно 8–15 центов.",
        "La variación aleatoria en cents se suma al ajuste fijo de cada doble. No afecta al original. Típico: 8–15 cents." } },

    { "knob.volumeVar", { "Level spread", "Разброс дБ", "Variación dB" } },
    { "help.volumeVar", {
        "Random level change per syllable, like a real singer who is never perfectly even. 0 keeps the level "
        "steady; 1–2 dB sounds natural, more makes the double audibly pump.",
        "Случайное изменение громкости на каждом слоге, как у живого исполнителя. 0 — ровно; 1–2 дБ звучит "
        "естественно, больше — дабл заметно «качает».",
        "Cambio aleatorio de nivel en cada sílaba, como un cantante real. 0 lo deja estable; 1–2 dB suena natural, "
        "más hace que el doble «bombee»." } },

    { "knob.outputGain", { "Output", "Выход", "Salida" } },
    { "help.outputGain", {
        "Overall level of the double. Lower it to tuck the double behind the lead vocal, raise it for a thicker, "
        "more equal pair. 0 dB is the same level as the input.",
        "Общая громкость дабла. Убавьте, чтобы спрятать дабл за основным голосом, прибавьте для плотной пары. "
        "0 дБ — как на входе.",
        "Nivel general del doble. Bájelo para esconder el doble detrás de la voz principal, súbalo para un par más "
         "denso. 0 dB es el mismo nivel que la entrada." } },
    { "help.outputGain.dual", {
        "Overall gain after mixing the original and the two doubles. Lower it to leave headroom and avoid clipping.",
        "Общий уровень после смешивания оригинала и двух даблов. Убавьте его, чтобы оставить запас и избежать клиппинга.",
        "Ganancia total después de mezclar el original con los dos dobles. Bájela para dejar margen y evitar la saturación." } },

    { "seed", { "Seed", "Сид", "Semilla" } },
    { "help.seed", {
        "The seed changes the pattern of timing, pitch and level variations. The same seed reproduces the same take.",
        "Сид меняет рисунок сдвигов, высоты и громкости. Тот же сид воспроизводит тот же дубль.",
        "La semilla cambia el patrón de desfases, tono y nivel. La misma semilla reproduce la misma toma." } },
    { "random", { "Random", "Случайно", "Aleatorio" } },
    { "help.random", {
        "Picks a random seed: a new take with the same settings.",
        "Выбрать случайный сид — новый дубль с теми же настройками.",
        "Elige una semilla aleatoria: una toma nueva con los mismos ajustes." } },

    { "preset", { "Preset", "Пресет", "Preajuste" } },
    { "help.preset", {
        "Factory and new user presets recall the sound and Tracks mixer. Seed and Solo stay as they are.",
        "Заводские и новые пользовательские пресеты загружают звук и микшер Tracks. Сид и соло не меняются.",
        "Los preajustes de fábrica y los nuevos de usuario recuperan el sonido y el mezclador Tracks. "
        "La semilla y el solo no cambian." } },
    { "preset.save", { "Save", "Сохранить", "Guardar" } },
    { "help.preset.save", {
        "Save the current sound and Tracks mixer settings as your own preset.",
        "Сохранить текущие настройки звука и микшера Tracks как свой пресет.",
        "Guarda el sonido y los ajustes del mezclador Tracks como preajuste propio." } },
    { "preset.delete", { "Delete", "Удалить", "Eliminar" } },
    { "help.preset.delete", {
        "Delete the selected user preset. Factory presets cannot be deleted.",
        "Удалить выбранный пользовательский пресет. Заводские удалить нельзя.",
        "Elimina el preajuste de usuario seleccionado. Los de fábrica no se pueden eliminar." } },
    { "preset.name.Natural", { "Natural", "Естественный", "Natural" } },
    { "preset.name.Tight", { "Tight", "Плотный", "Ajustado" } },
    { "preset.name.Subtle", { "Subtle", "Деликатный", "Sutil" } },
    { "preset.name.Loose", { "Loose", "Свободный", "Suelto" } },
    { "preset.name.FastRap", { "Fast rap", "Быстрый рэп", "Rap rápido" } },
    { "preset.name.WideChorus", { "Wide chorus", "Широкий хорус", "Coro amplio" } },
    { "preset.name.PopLead", { "Pop lead", "Поп-вокал", "Voz pop" } },
    { "preset.name.AiryBacks", { "Airy backing vocals", "Воздушный бэк-вокал", "Coros aéreos" } },
    { "preset.name.LongNotes", { "Long notes", "Длинные ноты", "Notas largas" } },
    { "preset.name.SpokenWord", { "Spoken word", "Разговорная речь", "Voz hablada" } },
    { "preset.name.QuietVoice", { "Quiet vocal", "Тихий вокал", "Voz suave" } },
    { "preset.name.TimingOnly", { "Timing only", "Только тайминг", "Solo tiempo" } },
    { "preset.name.QuietDoubles", { "Quiet doubles", "Тихие даблы", "Dobles suaves" } },
    { "preset.name.MonoDoubles", { "Two doubles in mono", "Два дабла в моно", "Dos dobles en mono" } },
    { "preset.name.OctaveBacks", { "Octave backing vocals", "Октавные бэки", "Coros en octavas" } },
    { "preset.name.MicroPitch", { "Micro pitch", "Микропитч", "Microafinación" } },
    { "preset.saveTitle", { "Save preset", "Сохранить пресет", "Guardar preajuste" } },
    { "preset.namePrompt", { "Preset name:", "Имя пресета:", "Nombre del preajuste:" } },
    { "preset.overwrite", {
        "A preset with this name already exists. Replace it?",
        "Пресет с таким именем уже есть. Заменить?",
        "Ya existe un preajuste con este nombre. ¿Reemplazarlo?" } },
    { "preset.deleteConfirm", { "Delete the selected preset?", "Удалить выбранный пресет?",
                                "¿Eliminar el preajuste seleccionado?" } },
    { "preset.factory", { "Factory", "Заводские", "De fábrica" } },
    { "preset.user", { "User", "Мои", "Del usuario" } },
    { "preset.invalidName", {
        "This name cannot be used. Avoid the characters < > : \" / \\ | ? * and the names of factory presets.",
        "Такое имя нельзя использовать. Не используйте символы < > : \" / \\ | ? * и имена заводских пресетов.",
        "Este nombre no se puede usar. Evite los caracteres < > : \" / \\ | ? * y los nombres de los preajustes de "
        "fábrica." } },
    { "preset.saveFailed", { "Could not save the preset.", "Не удалось сохранить пресет.",
                             "No se pudo guardar el preajuste." } },
    { "button.ok", { "OK", "OK", "Aceptar" } },
    { "button.cancel", { "Cancel", "Отмена", "Cancelar" } },

    { "language", { "Language", "Язык", "Idioma" } },
    { "help.language", {
        "Interface language. The choice is remembered for all projects.",
        "Язык интерфейса. Выбор запоминается для всех проектов.",
        "Idioma de la interfaz. La elección se recuerda para todos los proyectos." } },

    { "view.before", { "Before (input)", "До (вход)", "Antes (entrada)" } },
    { "view.after", { "After (double)", "После (дабл)", "Después (doble)" } },
    { "view.after.dual", { "After (mix)", "После (смесь)", "Después (mezcla)" } },
    { "view.waiting", { "Play to see the analysis", "Запустите воспроизведение, чтобы увидеть анализ",
                        "Reproduzca para ver el análisis" } },
    { "help.view", {
        "Aligned original and double. Cuts mark syllables, pauses and phrases. Hover over a segment for its shift.",
        "Синхронные осциллограммы оригинала и дабла. Линии отмечают слоги, паузы и фразы. Наведите курсор на сегмент, чтобы увидеть сдвиг.",
        "Ondas alineadas del original y el doble. Los cortes marcan sílabas, pausas y frases. Pasa el cursor para ver el desfase." } },
    { "help.view.dual", {
        "Cuts mark syllables, pauses and phrases. Coloured lines connect the original to each double. Hover over a segment for its shifts.",
        "Линии отмечают слоги, паузы и фразы. Цветные связи ведут от оригинала к даблам. Наведите курсор на сегмент, чтобы увидеть сдвиги.",
        "Los cortes marcan sílabas, pausas y frases. Las líneas de color conectan el original con cada doble. Pasa el cursor para ver los desfases." } },
    { "view.window", { "Window", "Окно", "Ventana" } },
    { "help.view.window", {
        "Length of the time window on the display: 2 s for detail, 8 s to see whole phrases.",
        "Длина окна на экране анализа: 2 с — подробно, 8 с — видно целые фразы.",
        "Duración de la ventana del análisis: 2 s para ver detalle, 8 s para ver frases enteras." } },
    { "view.window2", { "2 s", "2 с", "2 s" } },
    { "view.window4", { "4 s", "4 с", "4 s" } },
    { "view.window8", { "8 s", "8 с", "8 s" } },

    { "legend.syllable", { "Syllable", "Слог", "Sílaba" } },
    { "legend.phrase", { "Phrase start", "Начало фразы", "Inicio de frase" } },
    { "legend.shift", { "Shift", "Сдвиг", "Desfase" } },
    { "legend.silence", { "Silence", "Тишина", "Silencio" } },
    { "legend.silenceStart", { "Pause start", "Начало паузы", "Inicio de pausa" } },
    { "legend.slower", { "Slower", "Медленнее", "Más lento" } },
    { "legend.faster", { "Faster", "Быстрее", "Más rápido" } },
    { "legend.pitch", { "Pitch", "Высота", "Tono" } },

    { "unit.ms", { "ms", "мс", "ms" } },
    { "unit.dB", { "dB", "дБ", "dB" } },
    { "unit.cents", { "cents", "ц", "cents" } },

    { "latency", { "Latency", "Задержка", "Latencia" } },
    { "help.default", {
        "Click a value or use Tab to edit. Enter applies; Esc cancels.",
        "Щёлкните по значению или перейдите к нему через Tab. Enter применяет ввод, Esc отменяет.",
        "Haga clic en un valor o use Tab para editarlo. Intro aplica; Esc cancela." } },
};
// clang-format on
} // namespace

juce::String tr(Lang lang, std::string_view key)
{
    for (const Entry& e : kEntries)
        if (e.key == key)
            return juce::String::fromUTF8(e.text[static_cast<int>(lang)]);
    jassertfalse; // missing key
    return juce::String::fromUTF8(key.data(), static_cast<int>(key.size()));
}

std::vector<std::string_view> allStringKeys()
{
    std::vector<std::string_view> keys;
    keys.reserve(std::size(kEntries));
    for (const Entry& e : kEntries)
        keys.push_back(e.key);
    return keys;
}

const char* languageCode(Lang lang) noexcept
{
    switch (lang)
    {
        case Lang::RU: return "ru";
        case Lang::ES: return "es";
        case Lang::EN: break;
    }
    return "en";
}
} // namespace dbl::plugin
