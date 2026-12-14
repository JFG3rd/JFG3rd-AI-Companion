# User Manual

A friendly guide to living with your robot companion: how to talk to it, what it can do, and how to set it up the
way you like. No technical knowledge needed.

> Installing the software, flashing the devices or fixing the network? That is all in the
> [Setup and Technical Guide](SETUP.md).

**Contents**
1. [Meet your robot](#1-meet-your-robot)
2. [Talking to it](#2-talking-to-it)
3. [Things you can say](#3-things-you-can-say)
4. [Timers, alarms and reminders](#4-timers-alarms-and-reminders)
5. [Weather, air and warnings](#5-weather-air-and-warnings)
6. [Asking Claude anything](#6-asking-claude-anything)
7. [The cameras](#7-the-cameras)
8. [The face and the head](#8-the-face-and-the-head)
9. [The body screen](#9-the-body-screen)
10. [Companion Control, the web page](#10-companion-control-the-web-page)
11. [Your profile, costs and budgets](#11-your-profile-costs-and-budgets)
12. [Voices and volume](#12-voices-and-volume)
13. [Calibrating the radar](#13-calibrating-the-radar)
14. [Privacy at a glance](#14-privacy-at-a-glance)
15. [When something isn't right](#15-when-something-isnt-right)

---

## 1. Meet your robot

Your companion has three parts:

- **The head** sits on top. Its screen is a face with eyes that blink, look around and show feelings. It can turn
  and nod, and it has a small camera.
- **The body** is the large screen underneath. It shows a body that moves with the robot's mood, along with
  cards (weather, clock, reminders), captions of what is said, and a menu. It has the **speaker**, the
  **microphone**, a second camera and two keys: **Talk** and **Privacy**.
- **A small computer** (a Raspberry Pi) works quietly in the background. It listens, speaks, and talks to
  Claude, the AI that gives the robot its answers.

A radar beside the robot notices people, so the head can turn to look at whoever is nearest.

**What it can do for you**
- 💬 Talk with you in **English or German**: questions, chat, help with anything.
- ⏰ Set **timers, alarms and reminders**, including medication reminders.
- 🌦️ Tell you the **weather**, the air quality and pollen, and warn you of **official storm warnings**.
- 📷 Look at things you hold up ("What is this?") and **read text aloud** ("Scan this").
- 🧠 **Remember** what you tell it: your name, the people in your life, what you like.
- 👀 Turn to look at you and make **eye contact**.
- 🔒 Stop listening and stop looking the moment you press the red **Privacy** key.

---

## 2. Talking to it

There are three ways to get its attention. You choose which on the control page (*Talk → Listening*):

| Mode | How you start | Good for |
|---|---|---|
| **Tap to talk** (the usual) | Lay your hand or fingers flat along **the top of its head** for a moment, or press the **Talk** key or the green **🎤 Talk** button on the body | Everyday use; it only listens when you ask |
| **Wake phrase** | Say **"Hey Robot"**. It answers "Yes?" | Hands-free. You can also say it all in one go: "Hey Robot, what time is it?" |
| **Always** | Just speak | Only when you are alone: it treats everything it hears as meant for it |

**How you know it is listening:** the lights on the sides of the head turn **green**, the face looks curious,
and the Talk button on the body turns red. While it works out what you said, it shows its *thinking* face.

**Then it answers** out loud, starting within a few seconds. Its mouth moves as it speaks, and it nods or blinks
along with its sentences.

**Ask on without tapping again:** after an answer it keeps listening for about 6 seconds, so you can simply ask
the next question. If you say nothing, it goes back to waiting.

**Interrupt it any time:** tap its head, press Talk, or just say **"stop"**. It stops at once and listens.

**Captions:** the body can show, under the figure, what the robot says and what it heard from you, either as a
comic speech bubble or as a plain strip. Switch them on the control page (*Robot → Body display*).

> 💡 **Tip:** speak normally, at arm's length or a little more. It understands English and German and answers in
> the language you used.

---

## 3. Things you can say

These are understood **by the robot itself**: they are instant, free, and never sent to Claude. The whole
sentence has to be the command ("stop" works; "don't stop the music" is just conversation).

| Say (English) | Say (German) | What happens |
|---|---|---|
| stop · be quiet | stopp · sei still | Stops talking |
| privacy on · stop listening | Privatsphäre an | Privacy on (only the red key switches it off again) |
| what time is it · what's the date | wie spät ist es · welcher Tag ist heute | Says it and shows a big clock with this month's calendar |
| what's the weather · will it rain · how cold is it | wie ist das Wetter · regnet es heute | Today's weather and the weather card |
| what's the weather tomorrow | wie wird das Wetter morgen | Tomorrow's weather |
| how's the air · pollen | wie ist die Luft · Pollenflug | Air quality and pollen |
| set a timer for 10 minutes | stell einen Timer auf zehn Minuten | A timer (see section 4) |
| wake me at 7 | weck mich um 7 | An alarm |
| remind me at 8 pm to take my tablets | erinnere mich um 20 Uhr an meine Tabletten | A reminder |
| what are my reminders | meine Erinnerungen | Lists them |
| done · snooze | erledigt · später | Answers a reminder that is ringing |
| remember that my sister is called Anna | merk dir, dass … | Keeps a note about you |
| forget that I like tea | vergiss … | Removes that note |
| what is this? · scan this | was ist das? · scanne das | Uses the body camera (section 7) |
| what do you see? · look at me | was siehst du? · sieh mich an | Uses the head camera |
| follow me · stop following me | folge mir · nicht folgen | The head follows you, or stops |
| hold still · you can move again | — | The head stays still, or moves again |
| louder · quieter | lauter · leiser | Volume up or down |
| where am I? | wo bin ich? | Says how far away it sees you (for checking the radar) |
| thanks · close | danke · schließen | Closes a card on the screen |
| what can you do · help | was kannst du | Lists the commands |

**Everything else** ("Tell me a joke", "What should I cook tonight?", "Explain how vaccines work") goes to
Claude (section 6).

---

## 4. Timers, alarms and reminders

Just say it the way you normally would. Some examples:

- *"Set a timer for 10 minutes"* · *"Timer 5 minutes for the eggs"* · *"A timer for half an hour"*
- *"Wake me at 7"* · *"Wake me tomorrow at 6:30"* · *"Wake me on weekdays at 7"*
- *"Remind me every day at 8 pm to take my tablets"* · *"Remind me to call Anna in 20 minutes"*
- *"Remind me tomorrow to call the doctor"* (with no time given, "tomorrow" means 9 in the morning)
- German too: *"Weck mich werktags um halb sieben"*, *"Erinnere mich jeden Tag um acht Uhr abends, meine
  Tabletten zu nehmen"*

The robot repeats the time it understood, so you can correct it straight away. A plain "at 8" means the next 8
o'clock. A running timer counts down on the body's status bar. Ask *"how long is left?"* at any time.

**When it rings,** the robot chimes, says the reminder ("Reminder: take your tablets. Say done when you have."),
and shows a card. Medication reminders are **purple**. Then:

- say **"done"** (or "thanks", "I took them", "erledigt"), or tap the card, and it is finished;
- say **"snooze"** (or "later", "später"), and it comes back in 10 minutes;
- say nothing, and it asks again after 5 minutes, up to 3 times. After that it stops and lists the reminder as
  *Not answered* on the control page.

Reminders ring even during the quiet night hours (you asked for them). They survive a restart, and if the robot
was switched off, one that is less than 2 hours late still rings.

**Cancel:** *"Cancel the timer"*, *"cancel the reminder about Anna"*, *"cancel all reminders"*.

**On the control page,** the **Reminders** card on the *Home* page lists them all. There you can delete one, add
a reminder, alarm or timer (type the time as you would say it, such as "tomorrow at 8"), and choose how often it
repeats.

---

## 5. Weather, air and warnings

Ask *"What's the weather?"* and the robot tells you right away, for where it is. It shows a **weather card**: now,
the next hours and the next days, plus the **air quality** and any **high pollen** (birch, grass and others, in
season). The card stays until you **tap it** or say **"thanks"**.

The robot looks up the forecast at most once an hour and remembers it, so asking again is instant. More unusual
questions ("Should I take an umbrella to Hamburg tomorrow?") go to Claude, which looks them up.

**Official weather warnings (Germany).** The robot checks the German weather service's warnings for where it
is every 10 minutes. When a new warning arrives (storm, heavy rain, black ice…):
- a **red card** appears on the body, explaining what is coming and what to do;
- the status bar shows it in red until it is over;
- the robot **says it once**, the next time someone is near. It never does this during the **quiet hours**
  (10 pm–7 am by default); it waits until morning.

You choose on the control page (*Talk → Claude*, under the weather) how serious a warning must be before it
tells you, the quiet hours, and a **Test** button to see what a warning looks like.

---

## 6. Asking Claude anything

Anything that is not a command goes to **Claude**, the AI made by Anthropic. Claude knows your name, the
languages you speak, where the robot is (home or hospital) and the notes you've given it. It can **search the
web** and **look up the weather** to answer.

- **Speed:** the first words come about 2–3 seconds after you finish speaking. Answers that search the web take
  a little longer.
- **"Think harder":** the robot normally uses a fast, inexpensive model. Add *"think harder"* (or *"denk genauer
  nach"*) to a question for a more careful answer. Said on its own, it asks your previous question again, more
  carefully.
- **Small talk:** off by default, so it answers what you ask without chatting back. Switch it on (control page or
  the body's menu) if you'd like it to chat like a friend and ask you questions too.
- **Feelings:** Claude shows how it feels as it speaks. The face smiles, looks surprised or thoughtful, and the
  head nods when it agrees, shakes when it says no, and leans in when you share something personal.
- **Memory:** it remembers the conversation while you talk and forgets it after 10 quiet minutes. Your
  profile and notes are kept for good (section 11).

### The Workspace: writing instead of talking

On the control page, the **Workspace** page shows your conversation with the robot as it happens. You can also
**type** there, and paste or drop in:
- up to four **pictures** ("What plant is this?");
- up to three **documents**: PDF, Word or text files ("Summarise this letter").

It is the same conversation as the spoken one, so you can type a question and then ask a follow-up out loud.
Switch off *The robot says the answer* to get a longer, written answer only. **New conversation** starts afresh.

### The Archive: every answer, kept

Every question and answer is kept on the robot's own computer, in the **Archive** on the Workspace page. You can
search it, copy answers and delete entries. Answers are kept for 90 days by default; you can change that or
switch the archive off.

---

## 7. The cameras

The robot has **two cameras**. It never sends pictures anywhere unless you ask.

**The body camera** (sharp, fixed, looking forward) is for things you hold up:
- **"What is this?"** Hold something up and ask. The body shows what the camera sees with a **3-2-1
  countdown**, so you can aim it; then Claude tells you what it is.
- **"Scan this"** or *"read this to me"*. Hold up a page. The robot reads you a short summary, and the full text
  appears on the Workspace page.
- Hold things **at least 30–40 cm away**; the lens doesn't focus closer.
- Tap the live picture to take the photo at once.

**The head camera** (smaller, moves with the head) sees what the robot looks at, usually you:
- **"What do you see?"** or *"look at me"*. It takes a picture at once and describes it.
- **Eye contact:** while the head follows you, it uses this camera to find your face and look you in the eye. The
  pictures for this stay inside the robot and are never kept.
- A small **camera symbol** shows on the face whenever this camera is on.

**Privacy:** the red Privacy key switches **both** cameras off. The head then shows a crossed-out eye. On the
control page you can watch either camera live (*Robot → Camera*) and switch eye contact on or off.

---

## 8. The face and the head

**A face that lives.** The eyes blink (now and then one eye a little after the other), glance around, wink when
happy, and show nine feelings: happy, sad, surprised, curious, thinking, sleepy, excited, angry and neutral.

**Getting sleepy.** Left alone, it gets drowsy after 5 minutes and **falls asleep** after 15: the eyes close and
the lids slowly breathe. While it is sleepy the head stays still and the body rests. **Poke either screen** to
wake it. Someone arriving or talking to it wakes it too.

**Following people.** With *Follow people* on, the head turns toward the **nearest person**: first the eyes, then
the head. When everyone has left, it waits a moment and looks straight ahead again. Switch it on or off:
- by voice: *"follow me"* / *"stop following me"*;
- on the body's menu, or the **👀 Following** button on the control page.

You can also tell it where people's faces usually are (above, level with or below its eyes), depending on whether
it stands on a table or a shelf.

**Hold still.** Say *"hold still"* (or use **✋ Head still** on the control page or the body's menu) and the head
stops moving altogether; only the eyes move. *"You can move again"* releases it.

**Gestures.** It nods, shakes its head, tilts it ("hm?"), pulls back when startled, leans in, and glances away
for a moment when it starts to speak, as people do. If you are angry enough with it, it throws a small tantrum.

**The body moves with its feelings too.** Its arms sway gently and lift with each breath. Happy, it opens its
arms, bounces a little and sometimes waves. Sad, its arms hang and it sighs. Surprised, its hands fly up by its
face. Curious, it raises a hand. Thinking, it rests a hand on its chin. Excited, it pumps its arms and cheers.
Angry, it puts its fists on its hips. When the head nods, shakes or leans in, the body joins in, and while the
robot talks its hands move along now and then. Waking up, it stretches.

**When it starts up,** the head gently moves to the centre and looks left, right and up to check its motors. That
is normal.

**Change its looks.** On the control page (*Robot*):
- **Looks:** ready-made styles chosen from one dropdown, grouped into robots, women, men and *Clothes only*
  (just the clothes; the face, figure and voice stay). They come with different skin tones, hair, outfits and
  tops, a classic metal robot and a white modern robot. **Screenshot of both screens** (on the same card) shows one picture of the
  head's and the body's screens on the card, with **Save as …** under it to keep it as a file. Both are taken
  at the same moment and laid out as on the robot: the head above the body's neck, both at their real sizes.
  It's handy for judging a look from afar.
- **Face:** face shape, hairstyle, nose (*Natural* is shaded in the face's own skin tones) and its size (*Nose size*, 50–250 %), colours, eyelashes and
  lips, plus the face's width and height so it fits the body.
- **Body display:** the figure (feminine, masculine, neutral, metal robot or white modern robot), outfit (pants,
  skirt, dress), the **Shirt** worn with pants or a skirt (plain, buttoned with long or short sleeves, shirt and
  tie, turtleneck sweater, T-shirt; the tie's colour is picked to go with the shirt) and colours, a
  **Heartbeat** switch to show or hide the beating heart on the chest, plus the body's size and position under the head. Each figure remembers its own size.
  Five sliders shape the figure: **torso length and width, leg length and width, and hip width** (100 % is the
  standard shape). They stay when you choose another look. Longer legs reach further down; a caption is simply shown over
  the legs and feet. Only the status bar stops them.

**Tap the head's screen** to see its status (Wi-Fi, connection, radar) for 10 seconds.

---

## 9. The body screen

**What you see:** the body figure, which moves with the robot's mood; cards beside it or full screen;
captions underneath; and a **status bar** along the bottom.

**Cards** (weather, clock, warnings, reminders, photos) stay until you **tap them** or say **"thanks"**.

**The menu.** Tap **≡ Menu** at the bottom right (or press and hold the status bar). It shows:
- the robot's status (connection, signal, radar);
- a live radar picture of the people it sees;
- **Volume** and **Brightness** sliders, **Speaker mute**, **Privacy**, **Small talk**, **Follow people**,
  **Head still**;
- the camera buttons (**📷 What is this?**, **Scan**) and **Calibrate radar**.

It closes with **Close**, or by itself after a minute.

**The two keys**

| Key | Press | Hold | Light |
|---|---|---|---|
| **Talk** (key 1) | Start listening (or stop it talking) | 2 s: restart the body | Blue when connected |
| **Privacy** (key 2) | Privacy on or off | — | Green normally, **red while privacy is on** |

Other key colours: amber means it is connecting; purple means it is in Wi-Fi setup mode; dim white means there
is no network.

**The status bar** can show more or less. Choose a layout on the control page or in the menu (*Status bar*):
*Full*, *Standard*, *Simple*, *Clock*, *Network* (for Wi-Fi trouble) or *Minimal*. The listening mode, privacy and
any timer are always shown. If the head loses power, **On battery** appears in red. If its battery runs down although it is plugged in (a charger that gives too little), the robot says so and **Not charging** appears; try another socket or charger.

---

## 10. Companion Control, the web page

Everything can be set up from a browser on your phone, tablet or computer. Your device must be **on the same
Wi-Fi as the robot** (not a guest network).

Open **`https://<robot-address>:8443/`**. Whoever set up the robot can give you the address and the password.

### Once per phone or computer: trust the robot

The robot has its own security certificate. Install it once, and your browser will stop warning you:

1. Open **`http://<robot-address>:8080/ca`** (note: *http*, without the "s").
2. **iPhone / iPad:** tap *Download the profile* → *Allow*, then *Settings → Profile Downloaded → Install*, then
   *Settings → General → About → Certificate Trust Settings* and switch on **JFG3rd Robot CA**.
3. **Mac:** *Download the certificate* and open it. In Keychain Access, double-click **JFG3rd Robot CA** →
   *Trust* → *Always Trust*. (Firefox keeps its own list: Settings → Certificates → Import.)

This certificate is only trusted for the robot's own pages, never for other websites.

### One login for everything

The control page, the head's page and the body's page share **one login**. Log in on one and the others open
without asking. A login lasts 30 days. Change the password under *Settings → Login & security*; that page also
has **Log out everywhere**, which ends every login on every device.

**New head or body?** When a device asks to join, it shows a **six-digit code** on its screen, and the control
page shows the same code. Accept only if the two codes match.

### The pages

| Page | What's there |
|---|---|
| **Home** | Is everything connected? Today's cost, quick buttons (*Listen now*, *Weather card*, *Clock card*, *New conversation*, *Stop talking*), the **Reminders** card, the last answers |
| **Talk** | **Listening** (mode, wake phrase, replies, how long it listens after an answer) and **Claude** (model, small talk, web search, feelings, weather and warnings) |
| **Workspace** | Write to the robot with text, pictures and documents; the **Archive** |
| **Robot** | **Looks**, **Face**, **Body display**, **Voice**, **Emotion**, **Gesture**, **Head**, **Camera** |
| **Radar** | A live picture of where people are, and the radar calibration |
| **Settings** | The **Claude API key**, **Costs & budgets**, **Profile**, the status bar, the head's Wi-Fi, **Login & security** |
| **Logs** | What the robot has been doing, for troubleshooting |
| **Console** | Type commands directly (for the technically minded; type `help`) |

The side menu also has the quick switches: volume, **Mute**, **Privacy**, the cameras, **✋ Head still**,
**👀 Follow people** and **Screenshot** (downloads it at once; it also shows on the *Looks* card). At the bottom, **Auto · Light · Dark** chooses the colours.

> 💡 **Hold the mouse over any button** to see what it does.

---

## 11. Your profile, costs and budgets

### Your profile

Claude only knows what the robot tells it. On *Settings → Profile*:
- **Name**, **Languages** and **Things to know**: a few sentences about you.
- **Places:** add *Home*, *Hospital* and so on, each with its city. At each place, press **Here now** once; from
  then on the robot recognises where it is from the Wi-Fi it is on, and gives the right local weather.
- **Notes:** things to remember. Add them on the card, or by voice: *"Remember that my sister is called Anna."*
  The robot repeats the note back, so you can hear it understood. *"Forget that I like tea"* removes one.

Your profile stays on the robot's own computer. It goes to Claude only as part of a conversation.

### The Claude key

The robot needs an **API key** from an Anthropic account with credit (console.anthropic.com → *API keys*).
Paste it on *Settings → Claude API key* and press **Save key**, then **Test**. The key is never shown again; the
page only shows its last four characters.

### What it costs

The robot keeps track of what it spends. A typical answer costs well under a cent, a weather or web search answer
1–3 cents. Answers the robot gives itself (time, weather, timers, commands) are free.

On *Settings → Costs & budgets*:
1. Enter the **credit** shown on your Anthropic account (repeat after each top-up).
2. Optionally set a **daily** and a **monthly budget**. At 80 % it tells you; at the limit it switches to the
   cheapest model (or politely declines, if you prefer).
3. *Warn below* gives a warning when the credit runs low.

The body's status bar can show the credit left ("Claude $18.40"): always, only when low, or never.

---

## 12. Voices and volume

**Volume:** say *"louder"* / *"quieter"*, use the slider in the body's menu, or the one on the control page.

**Speaker maximum** (*Robot → Voice*): the speaker distorts if pushed too hard, so this sets how loud "100 %"
really is. The default of 60 gives clean sound at full volume.

**Choosing a voice** (*Robot → Voice*): pick a language, then a voice (women's, men's, and sets with many
speakers to choose from), press **Preview** to hear it, and **Use this voice** to keep it. **Pitch** makes it
deeper or higher, **Speed** slower or faster. English and German each have their own voice. All voices run on
the robot itself, so nothing you say to be spoken leaves the house.

---

## 13. Calibrating the radar

The radar has to learn which way it is pointing. You do this once, and again if the robot or the radar is moved.

**You need:** only you in front of the robot, and a straight line on the floor (tape), parallel to the robot's
face, about **1 m in front of it** (or 70 cm, where you usually sit), reaching about 1 m to each side.

**Start** by saying *"calibrate the radar"* (or *"…at 70 centimetres"*), from the body's menu
(**Calibrate radar**), or from the control page's *Radar* page.

**Then follow the spoken prompts.** You can answer by voice: *"start"*, *"save"*, *"again"*, *"cancel"*.
1. Check that only you appear on the radar picture, and say **start**.
2. Stand still at the end of the line **on your left**, facing the robot. When it says *walk*, walk slowly to
   the other end and stand still.
3. When it asks, walk slowly back and stand still.
4. It tells you the result. Say **save**, or **again** to repeat.

**Check it:** stand in front of the robot and ask **"Where am I?"**. It tells you how far away it sees you and on
which side. The radar is accurate to about 15 cm.

---

## 14. Privacy at a glance

- **The red Privacy key** stops the microphone and both cameras, immediately and in every mode. Use it for phone
  calls and private conversations. Only the key switches privacy off again.
- **Speech:** the robot turns your speech into text on its own computer. No recordings are kept. Only the
  *text* of what you ask Claude leaves the house, and only when Claude is answering.
- **Commands** (time, weather, timers, follow me…) never leave the robot.
- **Pictures** go to Claude only when you ask ("What is this?"). Eye contact pictures never leave the robot.
- **Your profile, notes, reminders and the archive** stay on the robot's own computer.
- **Weather:** only the name and coordinates of the place are sent to the weather services.
- **The web pages** work only in your own network and are protected by the robot's login.

---

## 15. When something isn't right

| Problem | Try this |
|---|---|
| It doesn't react when I talk | Is **Privacy** on (red key)? Are the head's lights green? In *tap to talk* mode, tap first. Is the body's status bar showing the Pi as connected? |
| It hears me but says it can't answer | It will say why: no internet, no Claude key, or no credit left. Check *Settings → Claude API key* (**Test**) and *Costs & budgets* |
| A tap on the head doesn't work | Lay your fingers flat along the whole top of the head; a fingertip isn't enough. The tap sensitivity can be raised on *Talk → Listening* |
| It starts listening by itself | Lower the head-tap sensitivity, or use *tap to talk* instead of the wake phrase |
| The control page won't open | Your phone or computer must be on the robot's Wi-Fi. Use `https://` and port `:8443` |
| The browser warns about the certificate | Install the robot's certificate once (section 10) |
| "My power is off, I'm running on battery" | The head's charger or cable has come loose. It says *"My power is back"* when fixed |
| The camera says it is locked | Wait a moment after the robot starts; it unlocks once everything is connected |
| The head restarted | It reconnects by itself within a few seconds. If it happens often, see the *Logs* page or tell the person who looks after the robot |
| Forgotten the password | It can be reset on the robot's computer: see [SETUP.md](SETUP.md#logins-https-and-pairing-admin) |
| The head doesn't look at me | Is *Follow people* on? Is *Head still* on? Has the radar been calibrated (section 13)? |

For anything deeper (installing, updating, networks, ports) see the [Setup and Technical Guide](SETUP.md).
