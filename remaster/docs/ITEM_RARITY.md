# Item rarity

The remaster ranks weapons and armor in five tiers. The tier changes how an item's name is
shown. It never changes the item itself: stats, prices in the game data and saves stay
exactly as in the original game.

| Tier | Name color | Meaning |
|---|---|---|
| Common | white (original colors) | Basic, worn or rusty gear found everywhere, in many copies. |
| Rare | green | Better versions that are still easy to find, with several copies. |
| Epic | purple | Hard to find and clearly stronger, or a named one-off of moderate power. |
| Legendary | gold | The best item of its class, usually a single copy. |
| Divine | orange, shimmering | Reserved for the very top end-game items. |

## How it behaves in the game

- The item name in the message box (bottom bar) uses the tier color, and the item tooltip
  starts with the tier name.
- Common items keep the original colors, so magick items stay blue and hexed (cursed)
  items stay orange, as in the original game.
- Divine names shimmer: a bright band sweeps across the orange letters. In the compact
  interface (F10) they are plain orange.
- Magick items reveal their tier only once identified, like their other magick
  properties. Unidentified items show no tier.
- Divine items are priceless. The tooltip shows "Value: Priceless", and merchants
  neither buy nor sell them. This is handled by the engine, so item data in the game files
  and saves are unchanged. The game's fonts have no infinity sign, so the word "Priceless"
  is used.
- Because the tier color replaces the original blue name of magick items, weapons and
  armor also show their aptitude as a label: **Magick** (blue), **Tech** (brass) or
  **Neutral** (gray). It appears right after the name in the message box (when there is
  room) and as the second line of the tooltip. It comes from the item's magick/tech
  complexity, the same value the original game uses, so it is shown even before an item
  is identified, as the blue name was.
- The tier is never written to a save. Saves stay compatible with the original game in
  both directions.

## Where the data lives

`remaster/data/rarity.ini` is shipped next to the executable as `rarity.ini`. Each line is

```
<description number> = <tier>   ; name
```

The description number is the item's identified name entry in `mes\description.mes`
(standard items) or the module's `mes\gamedesc.mes` (named and unique items). Edit the file
to change a tier; items that are not listed keep their normal name color.

## Sources

- **Game data**, from an installation with the Unofficial Arcanum Patch (UAP) 2.0.2:
  `mes\description.mes` (in `Arcanum5.dat`) and `mes\gamedesc.mes` (in
  `modules\Arcanum.PATCH1`). These are the authoritative names and numbers, including items
  that the UAP restores or adds. Every entry of both files was checked; anything that is
  weapon or armor is in the table.
- **Lilura1's Arcanum guides** (blog): "Best Weapons" and "Best Armor, Shields, Helmets,
  Gloves, Boots". They mark the best item per group in bold or with "best in Arcanum".
  They do not state how common items are, so they were used for the top tiers only.
  - https://lilura1.blogspot.com/2021/02/Arcanum-Best-Weapons-Melee-Bows-Firearms-Throwing.html
  - https://lilura1.blogspot.com/2021/02/Arcanum-Best-Armor-Shields-Helmets-Gloves-Boots.html
  - https://lilura1.blogspot.com/2021/02/Iron-Clan-Armor-Arcanum.html
- The Arcanum Fandom wiki (Items, Description.mes, Gamedesc.mes, Unique items) could not
  be read by automated tools (it answers HTTP 402). Its `.mes` pages are copies of the game
  files above, which were read directly instead.

## Rules used

**Common**: base and damaged versions of every weapon and armor type (Dagger, Rusty Sword,
Short Bow, Old Revolver, Leather Armour, Helmet, Boots, Wooden Shield, plain clothes and
dresses, copper and wooden rings).

**Rare**:
- "Quality", "Fine" and "Finely Crafted" items.
- The Charmed and Magick magick series (the first two of four enchantment levels).
- Envenomed and Charged tech variants.
- Mid-range firearms (Shotgun, Hunting Rifle, Hushed and High Velocity pistols).
- Better armor that shops stock (Studded Leather, guard armor, Oiled Chainmail, Bronzed Plate).
- Jeweled rings and necklaces.
- Hexed (cursed) random items: they have a name and a special effect, but they carry
  penalties and turn up as random loot.

**Epic**:
- The Mystic and Arcane magick series. The guides call several Arcane items the best in
  their group (Arcane Great Sword, Arcane Platemail, Arcane Ring), but they can be found or
  farmed more than once, so they stay below the one-of-a-kind items.
- Strong tech items that are crafted from schematics (Pyrotechnic Axe, Compound Bow,
  Machined Platemail, Flow Disruptor Shield, Elephant Gun, Hand Cannon).
- Elven, dwarven and mithril armor, Dragon Skin Leather.
- Named or unique items of moderate power: quest rewards, the Mastery Medallions, and the
  items the UAP restores.

**Legendary**: unique items that the guides name as the best of their class:

| Item | Slot | Why |
|---|---|---|
| Azram's Star | throwing | "best throwing weapon" |
| Aerial Decapitator | throwing | "best Neutral throwing weapon" |
| Droch's Warbringer | firearm | end-game Vendigrothian firearm |
| Sword of Baltar | sword | "best Neutral weapon" |
| Ellumyn's Bow | bow | "best bow" |
| Staff of Xoranth | staff | "best staff" |
| Harrow | axe | unique dwarven axe, best tech axe pick |
| Iron Clan Hammer | hammer | "best tech weapon" |
| Sharp Shooter's Pistol | pistol | best pistol pick |
| The Bangellian Scourge | sword | unique hexed evil-wield sword |
| Amulet of N'Tala | amulet | "best amulet" |
| Amulet of K'an-el | amulet | listed among the best items |
| Screaming Shield | shield | "best magic shield" |
| Tempered Shield | shield | "best Neutral shield" |
| Nature's Wrath Helm | helmet | "best magic helmet" |
| Enchanted War Boots | boots | "best boots" |
| Iron Clan Armor | body armor | "the most impressive armor in Arcanum" (AC 45, DR +50) for a Tech character; was divine, lowered: Neutral and Magick characters have better body armor, and only small races (dwarf, gnome, halfling) can wear it |

**Divine**: the end-game items only.

| Item | Slot | Why |
|---|---|---|
| Torian Kel's Ancestral Sword | sword | end-game unique sword |
| Kryggird's Falchion | sword | "epic, end-game Neutral weapon", unique |

**Other decisions**
- Small and Large sizes of an armor share the tier of the normal size.
- Items in the 14000 range are the names that schematics give to crafted items. They have
  the same tier as the matching standard item.
- Grenades, ammunition, potions and other consumables are not ranked.
- "Unidentified â€¦" names are what unidentified magick items show. They are deliberately
  not ranked (the tier appears after identification).

## Uncertain classifications

No source available to these tools gives the power of these items, so their tier is an
estimate. Corrections are welcome; just edit `rarity.ini`.

- UAP additions (31078â€“31212 in `gamedesc.mes`), such as Ceremonial Dagger, Lloyd's Hammer,
  Witch's Dagger, Tempered Sword, Fawn's Bow and Suit of Resistance: set to Epic as named
  one-off items. Tempered Shield and Screaming Shield are Legendary because the guide names
  them the best shields.
- Fa'al Kin's Ring, Helmet, Amulet, Gauntlets, Boots and Dagger: Epic.
- Void Sword and Void Ring: Epic.
- Mastery Medallions (one per magick college): Epic.
- Pig Face Basset, Eye Gear and Chapeau of Magnetic Inversion: tech headgear. The guide calls
  the Chapeau the best tech helmet. It is crafted, so it is Epic.

## Full table

Generated from `remaster/data/rarity.ini`.

### Common (97)

| ID | Name | Kind |
|---|---|---|
| 30030 | Amulet | Armor |
| 8116 | Barbarian Clothes | Armor |
| 8050 | Battered Wooden Shield | Armor |
| 8053 | Boots | Armor |
| 8096 | Bronze Barbarian Clothes | Armor |
| 8044 | Chainmail | Armor |
| 8132 | Copper Ring | Armor |
| 8191 | Dented Iron Shield | Armor |
| 8184 | Eye Glasses | Armor |
| 8054 | Fancy Ring | Armor |
| 8043 | Guard Leather | Armor |
| 8086 | Heavy Rags | Armor |
| 8042 | Heavy Wool Clothes | Armor |
| 8051 | Helmet | Armor |
| 8110 | Jacket | Armor |
| 8067 | Large Guard Leather | Armor |
| 8066 | Large Heavy Wool Clothes | Armor |
| 8107 | Large Leather Armour | Armor |
| 8109 | Large Manservants Uniform | Armor |
| 8069 | Large Nice Suit | Armor |
| 8129 | Large Rustic Finery | Armor |
| 8106 | Large Wool Jacket | Armor |
| 8091 | Leather Armour | Armor |
| 8056 | Leather Gloves | Armor |
| 8055 | Medallion | Armor |
| 8263 | Miner's Helmet | Armor |
| 14122 | Miner's Helmet (schematic name) | Armor |
| 8049 | Nice Suit | Armor |
| 8133 | Plain Dress | Armor |
| 8046 | Priest Robes | Armor |
| 8126 | Rags | Armor |
| 8076 | Red Barbarian Clothes | Armor |
| 8094 | Robes | Armor |
| 8142 | Rustic Dress | Armor |
| 8117 | Rustic Finery | Armor |
| 8097 | Servants Clothes | Armor |
| 30097 | Servant's clothes | Armor |
| 8139 | Servant's Dress | Armor |
| 8168 | Shoes | Armor |
| 8124 | Small Barbarian Clothes | Armor |
| 8104 | Small Bronze Barbarian Clothes | Armor |
| 8060 | Small Chainmail | Armor |
| 8059 | Small Guard Leather | Armor |
| 8058 | Small Heavy Wool Clothes | Armor |
| 8118 | Small Jacket | Armor |
| 8099 | Small Leather Armour | Armor |
| 8105 | Small Manservants Clothes | Armor |
| 8065 | Small Nice Suit | Armor |
| 8134 | Small Plain Dress | Armor |
| 8062 | Small Priest Robes | Armor |
| 8084 | Small Red Barbarian Clothes | Armor |
| 8102 | Small Robes | Armor |
| 8143 | Small Rustic Dress | Armor |
| 8125 | Small Rustic Finery | Armor |
| 8140 | Small Servant's Dress | Armor |
| 8078 | Small Suede Jacket | Armor |
| 8098 | Small Wool Jacket | Armor |
| 8070 | Suede Jacket | Armor |
| 8185 | Top Hat | Armor |
| 8283 | Wooden Ring | Armor |
| 8190 | Wooden Shield | Armor |
| 8090 | Wool Jacket | Armor |
| 8170 | Worn Boots | Armor |
| 8172 | Worn Ladies Boots | Armor |
| 31167 | Worn Large Leather Armor | Armor |
| 8169 | Worn Shoes | Armor |
| 8052 | Gauntlets | Gloves/gauntlets |
| 6031 | Axe | Weapon |
| 6177 | Bone Dagger | Weapon |
| 6164 | Boomerang | Weapon |
| 6035 | Bow | Weapon |
| 6034 | Broadsword | Weapon |
| 6029 | Dagger | Weapon |
| 6081 | Flintlock Pistol | Weapon |
| 6074 | Hammer | Weapon |
| 6178 | Kite Sword | Weapon |
| 6117 | Large Pipe | Weapon |
| 6032 | Mace | Weapon |
| 6175 | Oak Axe Handle | Weapon |
| 6082 | Old Flintlock Pistol | Weapon |
| 6080 | Old Revolver | Weapon |
| 6047 | Railroad Spike | Weapon |
| 6033 | Revolver | Weapon |
| 6108 | Rifle | Weapon |
| 6109 | Rusted Rifle | Weapon |
| 6066 | Rusty Axe | Weapon |
| 6090 | Rusty Broadsword | Weapon |
| 6050 | Rusty Dagger | Weapon |
| 6075 | Rusty Hammer | Weapon |
| 6072 | Rusty Mace | Weapon |
| 6056 | Rusty Sword | Weapon |
| 6097 | Short Bow | Weapon |
| 6060 | Short Sword | Weapon |
| 6037 | Staff | Weapon |
| 6176 | Stiletto | Weapon |
| 6030 | Sword | Weapon |
| 6052 | Throwing Dagger | Weapon |

### Rare (276)

| ID | Name | Kind |
|---|---|---|
| 8200 | "Sunday's Best" Dress | Armor |
| 8093 | Basic Machined Plate | Armor |
| 8075 | Basic Platemail | Armor |
| 30829 | Boots of Seering Pain | Armor |
| 30830 | Boots of the Dark Toll | Armor |
| 30792 | Borrigans Weight Chain Mail | Armor |
| 8095 | Bronzed Plate | Armor |
| 8155 | Caladon Elite Guard Chainmail | Armor |
| 30487 | Cassie's Necklace | Armor |
| 8178 | Chain Gloves | Armor |
| 30795 | Chain Mail of Uncertainty | Armor |
| 8221 | Charmed Chainmail | Armor |
| 8264 | Charmed Helmet | Armor |
| 8208 | Charmed Leather Armour | Armor |
| 8250 | Charmed Platemail | Armor |
| 8272 | Charmed Ring | Armor |
| 8232 | Charmed Robes | Armor |
| 8259 | Charmed Shield | Armor |
| 8240 | Charmed Traveler's Cloak | Armor |
| 30802 | Chill Plate Mail | Armor |
| 30815 | Chill Shield | Armor |
| 30803 | Consuming Plate Mail | Armor |
| 30875 | Cynthia Boggs' Locket | Armor |
| 30793 | Dark Chain Mail | Armor |
| 30800 | Dark Robes | Armor |
| 30808 | Dark Winds Barbarian Armour | Armor |
| 8162 | Decent Gold Ring | Armor |
| 8289 | Diamond Necklace | Armor |
| 8282 | Diamond Ring | Armor |
| 30796 | Diseased Chain Mail | Armor |
| 30769 | Diseased Leather Armour | Armor |
| 14087 | Electro Armour (schematic name) | Armor |
| 8229 | Electro-Armor | Armor |
| 8136 | Elegant Dress | Armor |
| 8286 | Emerald Necklace | Armor |
| 8279 | Emerald Ring | Armor |
| 30770 | Evil's Burn Leather Armour | Armor |
| 30809 | Evil's Resonance Barbarian Armour | Armor |
| 8183 | Eye Gear | Armor |
| 8181 | Fine Helmet | Armor |
| 8167 | Fine Stout Boots | Armor |
| 30840 | Frigid Medallion | Armor |
| 8158 | Gnomish Chainmail | Armor |
| 8290 | Goggled Helmet | Armor |
| 14117 | Goggled Helmet (schematic name) | Armor |
| 30681 | Great Aunt Ester's Amulet | Armor |
| 8199 | Great Helm | Armor |
| 8112 | Guard Chainmail | Armor |
| 8113 | Guard Plate | Armor |
| 30837 | Hellfire Medallion | Armor |
| 30820 | Helm of Dark Power | Armor |
| 30816 | Helm of Madness | Armor |
| 30819 | Helm of Stolen Life | Armor |
| 30817 | Helmet of Yzar's Cost | Armor |
| 30806 | Hexed Barbarian Armour | Armor |
| 30826 | Hexed Boots | Armor |
| 30768 | Hexed Leather Armour | Armor |
| 30838 | Hexed Medallion | Armor |
| 30834 | Hexed Ring of Protection | Armor |
| 30811 | Hexed Shield | Armor |
| 8193 | Kite Shield | Armor |
| 8171 | Ladies Fancy Boots | Armor |
| 8088 | Large Basic Platemail | Armor |
| 8108 | Large Bronzed Plate | Armor |
| 8210 | Large Charmed Leather Armour | Armor |
| 8231 | Large Electro-Armor | Armor |
| 8213 | Large Magick Leather Armour | Armor |
| 8087 | Large Oiled Thieves Leather | Armor |
| 8089 | Large Smoking Jacket | Armor |
| 8127 | Large Studded Leather | Armor |
| 8147 | Large Venom-Shielded Garment | Armor |
| 8073 | Machined Plate | Armor |
| 8223 | Magick Chainmail | Armor |
| 8265 | Magick Helmet | Armor |
| 8211 | Magick Leather Armour | Armor |
| 8252 | Magick Platemail | Armor |
| 8273 | Magick Ring | Armor |
| 8234 | Magick Robes | Armor |
| 8114 | Magick Robes | Armor |
| 8260 | Magick Shield | Armor |
| 8242 | Magick Traveler's Cloak | Armor |
| 30836 | Medallion of Dark Magicks | Armor |
| 30839 | Medallion of Dark Strength | Armor |
| 8166 | Metal Boots | Armor |
| 30771 | Mezok's Langouring Leather Armour | Armor |
| 8285 | Mithril Ring | Armor |
| 8201 | Officer's Uniform | Armor |
| 8092 | Oiled Chainmail | Armor |
| 8071 | Oiled Thieves Leather | Armor |
| 8182 | Pig Face Basset | Armor |
| 31144 | Pilgrim's Robes | Armor |
| 30805 | Plate Mail of Dark Power | Armor |
| 30804 | Plate Mail of Uncertainty | Armor |
| 31135 | Poisoned Plate Mail | Armor |
| 30841 | Poisoned Plate Mail | Armor |
| 8192 | Quality Iron Shield | Armor |
| 8248 | Quality Robes | Armor |
| 30866 | Raymond's Fine Spectacles | Armor |
| 30831 | Ring of Dark Magicks | Armor |
| 30832 | Ring of Shadows | Armor |
| 30833 | Ring of Unholy Fire | Armor |
| 30835 | Ring of Violent Force | Armor |
| 30797 | Robes of Confusion | Armor |
| 30798 | Robes of Evil Necromancy | Armor |
| 8287 | Ruby Necklace | Armor |
| 8280 | Ruby Ring | Armor |
| 8288 | Sapphire Necklace | Armor |
| 8281 | Sapphire Ring | Armor |
| 30827 | Shackled Boots | Armor |
| 30813 | Shield of Anger | Armor |
| 30814 | Shield of Uncertainty | Armor |
| 30082 | Signet Ring | Armor |
| 8284 | Silver Ring | Armor |
| 8101 | Small Basic Machined Platemail | Armor |
| 8083 | Small Basic Platemail | Armor |
| 8103 | Small Bronzed Plate | Armor |
| 8222 | Small Charmed Chainmail | Armor |
| 8209 | Small Charmed Leather Armour | Armor |
| 8251 | Small Charmed Platemail | Armor |
| 8233 | Small Charmed Robes | Armor |
| 8241 | Small Charmed Traveler's Cloak | Armor |
| 8230 | Small Electro-Armor | Armor |
| 8137 | Small Elegant Dress | Armor |
| 8120 | Small Guard Chainmail | Armor |
| 8121 | Small Guard Plate | Armor |
| 8081 | Small Machined Plate | Armor |
| 8224 | Small Magick Chainmail | Armor |
| 8212 | Small Magick Leather Armour | Armor |
| 8253 | Small Magick Platemail | Armor |
| 8122 | Small Magick Robes | Armor |
| 8235 | Small Magick Robes | Armor |
| 8243 | Small Magick Traveler's Cloak | Armor |
| 8202 | Small Officer's Uniform | Armor |
| 8100 | Small Oiled Chainmail | Armor |
| 8079 | Small Oiled Thieves Leather | Armor |
| 8249 | Small Quality Robes | Armor |
| 8085 | Small Smoking Jacket | Armor |
| 8119 | Small Studded Leather | Armor |
| 8146 | Small Venom-Shielded Garment | Armor |
| 8077 | Smoking Jacket | Armor |
| 30751 | Star of Soul Bonding (hexed) | Armor |
| 8111 | Studded Leather | Armor |
| 30828 | Tainted Boots | Armor |
| 8205 | Teamster Gloves | Armor |
| 30799 | Tempestuous Robes | Armor |
| 30810 | Time Ravaged Barbarian Armour | Armor |
| 30772 | Torag's Price Leather Armour | Armor |
| 8276 | Vendigrothian Padded Leather Gloves | Armor |
| 30801 | Venomous Robes | Armor |
| 30812 | Venomous Shield | Armor |
| 8145 | Venom-Shielded Garment | Armor |
| 8207 | Wheel Clan Spectacles | Armor |
| 14119 | Wheel Clan Spectacles (schematic name) | Armor |
| 30794 | Zhar's Fear Chain Mail | Armor |
| 30823 | Baneful Gauntlets | Gloves/gauntlets |
| 8268 | Charmed Gauntlets | Gloves/gauntlets |
| 8175 | Dwarven Gauntlets | Gloves/gauntlets |
| 30825 | Gauntlets of Betrayal | Gloves/gauntlets |
| 30822 | Gauntlets of Tumultuous Power | Gloves/gauntlets |
| 30821 | Hexed Gauntlets | Gloves/gauntlets |
| 8179 | Light-Fingered Gauntlets | Gloves/gauntlets |
| 8176 | Machined Gauntlets | Gloves/gauntlets |
| 8269 | Magick Gauntlets | Gloves/gauntlets |
| 30824 | Tainted Gauntlets | Gloves/gauntlets |
| 8177 | War Gauntlets | Gloves/gauntlets |
| 6153 | Acid Gun | Weapon |
| 14101 | Acid Gun | Weapon |
| 30748 | Axe of Creeping Death | Weapon |
| 30745 | Axe of Dark Lightning | Weapon |
| 6071 | Axe of Strength | Weapon |
| 30744 | Axe of Wrathful Judgment | Weapon |
| 6166 | Balanced Boomerang | Weapon |
| 30741 | Black Stone Blade | Weapon |
| 30757 | Blade of Malevolent Storm | Weapon |
| 30740 | Blade of Unholy Fire | Weapon |
| 30755 | Blade of Vicious Haste | Weapon |
| 6165 | Bladed Boomerang | Weapon |
| 30758 | Blood Lusted Bow | Weapon |
| 30762 | Bow of Derzin's Blindness | Weapon |
| 30761 | Bow of the Chill Reaper | Weapon |
| 30760 | Broloch's Choice Bow | Weapon |
| 6058 | Caladon Elite Sword | Weapon |
| 6167 | Chakram | Weapon |
| 6132 | Charged Axe | Weapon |
| 14083 | Charged Sword | Weapon |
| 6126 | Charged Sword | Weapon |
| 6134 | Charmed Axe | Weapon |
| 6148 | Charmed Bow | Weapon |
| 6122 | Charmed Dagger | Weapon |
| 6142 | Charmed Great Sword | Weapon |
| 6138 | Charmed Mace | Weapon |
| 6160 | Charmed Staff | Weapon |
| 6127 | Charmed Sword | Weapon |
| 6119 | Clarington Rifle | Weapon |
| 6091 | Claymore | Weapon |
| 30765 | Dark Wizard's Staff | Weapon |
| 6099 | Elven Hunter's Bow | Weapon |
| 6042 | Enchanted Sword | Weapon |
| 6131 | Envenomed Axe | Weapon |
| 14121 | Envenomed Axe | Weapon |
| 14112 | Envenomed Bow | Weapon |
| 6147 | Envenomed Bow | Weapon |
| 14120 | Envenomed Sword | Weapon |
| 6038 | Envenomed Sword | Weapon |
| 30736 | Evil's Whisper Dagger | Weapon |
| 6063 | Falchion | Weapon |
| 6086 | Fancy Pistol | Weapon |
| 6051 | Fine Steel Dagger | Weapon |
| 6121 | Finely Crafted Dagger | Weapon |
| 6092 | Flamberge | Weapon |
| 30742 | Flow Reaper's Sword | Weapon |
| 6101 | Folding Rifle | Weapon |
| 30719 | Fool's Dagger | Weapon |
| 30763 | Grack's Burdensome Staff | Weapon |
| 30721 | Hammer of Impotence | Weapon |
| 6116 | Hand Crafted Flintlock | Weapon |
| 30764 | Hexed Berserker's Staff | Weapon |
| 30722 | Hexed Dagger | Weapon |
| 14105 | High Velocity Pistol | Weapon |
| 6085 | High Velocity Pistol | Weapon |
| 6046 | Hunting Rifle | Weapon |
| 30759 | Hurtful Long Bow | Weapon |
| 6084 | Hushed Pistol | Weapon |
| 6115 | Hushed Revolver | Weapon |
| 6062 | Katana | Weapon |
| 30737 | Knife of Foul Creeper | Weapon |
| 6107 | Levered Machine Gun | Weapon |
| 30735 | Life Stealer Dagger | Weapon |
| 30720 | Lingering Sword | Weapon |
| 6098 | Long Bow | Weapon |
| 14107 | Long Range Pistol | Weapon |
| 6088 | Long Range Pistol | Weapon |
| 30738 | Lorek's Baneful Blade | Weapon |
| 30750 | Mace of Betrayal | Weapon |
| 6077 | Machined Hammer | Weapon |
| 6054 | Mage's Dagger | Weapon |
| 6135 | Magick Axe | Weapon |
| 6149 | Magick Bow | Weapon |
| 6123 | Magick Dagger | Weapon |
| 6143 | Magick Great Sword | Weapon |
| 6139 | Magick Mace | Weapon |
| 6161 | Magick Staff | Weapon |
| 6128 | Magick Sword | Weapon |
| 14125 | Mechanical Dagger | Weapon |
| 6053 | Mechanical Dagger | Weapon |
| 6068 | Power Axe | Weapon |
| 6067 | Quality Axe | Weapon |
| 6089 | Quality Broadsword | Weapon |
| 6076 | Quality Hammer | Weapon |
| 6073 | Quality Mace | Weapon |
| 6083 | Quality Revolver | Weapon |
| 6111 | Quality Staff | Weapon |
| 6057 | Quality Sword | Weapon |
| 6059 | Rapier | Weapon |
| 6045 | Repeater Rifle | Weapon |
| 6102 | Repeater Rifle Variant 1 | Weapon |
| 6103 | Repeater Rifle Variant 2 | Weapon |
| 14106 | Schreck's Multi-Barreled Pistol | Weapon |
| 6087 | Schreck's Pistol | Weapon |
| 6061 | Scimitar | Weapon |
| 6168 | Serrated Chakram | Weapon |
| 30734 | Shadow Hand Dagger | Weapon |
| 6110 | Shocking Staff | Weapon |
| 6036 | Shotgun | Weapon |
| 6112 | Staff of Healing | Weapon |
| 30767 | Staff of Hypocrisy | Weapon |
| 30766 | Staff of Wicked Force | Weapon |
| 30739 | Sword of Bangelian Scourge | Weapon |
| 6064 | Sword of Defense | Weapon |
| 30756 | Sword of Evil Infuriate | Weapon |
| 30743 | Sword of Pestilence | Weapon |
| 30754 | Sword of Seething Weakness | Weapon |
| 6040 | Tesla Rod | Weapon |
| 30752 | The Malefic Club | Weapon |
| 6159 | Tranquilizer Gun | Weapon |
| 14108 | Tranquilizer Gun | Weapon |

### Epic (242)

| ID | Name | Kind |
|---|---|---|
| 8203 | Amulet of Leadership | Armor |
| 30085 | Amulet of the Molochean Hand | Armor |
| 8227 | Arcane Chainmail | Armor |
| 8267 | Arcane Helmet | Armor |
| 8217 | Arcane Leather Armour | Armor |
| 8256 | Arcane Platemail | Armor |
| 8275 | Arcane Ring | Armor |
| 8238 | Arcane Robes | Armor |
| 8262 | Arcane Shield | Armor |
| 8246 | Arcane Traveler's Cloak | Armor |
| 31191 | Ashen Robes | Armor |
| 8187 | Chapeau of Magnetic Inversion | Armor |
| 8057 | Charged Ring | Armor |
| 31186 | Charming Medallion | Armor |
| 8154 | Creep Armour | Armor |
| 8204 | Dark Helm | Armor |
| 8161 | Dorian Amulet | Armor |
| 8151 | Dragon Skin Leather | Armor |
| 8048 | Dread Armour | Armor |
| 8156 | Dwarven Chainmail | Armor |
| 8197 | Dwarven Platemail | Armor |
| 8115 | Elite Plate | Armor |
| 8173 | Elven Boots | Armor |
| 8157 | Elven Chainmail | Armor |
| 30896 | Fa'al Kin's Amulet | Armor |
| 30898 | Fa'al Kin's Boots | Armor |
| 30895 | Fa'al Kin's Helmet | Armor |
| 30894 | Fa'al Kin's Ring | Armor |
| 8165 | Fated Ring | Armor |
| 8130 | Feather-Weight Chain | Armor |
| 31209 | Fleet Helm | Armor |
| 14084 | Flow Disruptor (schematic name) | Armor |
| 8258 | Flow Disruptor Shield | Armor |
| 8189 | Geleam's Helm | Armor |
| 8163 | Gilbert Bates Ring | Armor |
| 30021 | Gladys' Ring | Armor |
| 8180 | Gloves of Dexterity | Armor |
| 30028 | Gormek's Ring of Invisibilty | Armor |
| 8188 | Helm of Light | Armor |
| 31190 | Helmet of Strength | Armor |
| 8186 | Helmet of Vision | Armor |
| 30807 | Hero's Weakness Barbarian Armour | Armor |
| 30379 | Jewel of Hebe | Armor |
| 8219 | Large Arcane Leather Armour | Armor |
| 8153 | Large Dragon Skin Leather | Armor |
| 8128 | Large Elite Plate | Armor |
| 8292 | Large Feather-Weight Chain | Armor |
| 8291 | Large Machined Platemail | Armor |
| 8068 | Large Mithril Platemail | Armor |
| 8216 | Large Mystic Leather Armour | Armor |
| 8150 | Large Regenerative Jacket | Armor |
| 30372 | Lucky Medallion | Armor |
| 8045 | Machined Platemail | Armor |
| 14118 | Machined Platemail (schematic name) | Armor |
| 31160 | Magnus' Bracelet | Armor |
| 30569 | Mastery Medallion of Air | Armor |
| 30567 | Mastery Medallion of Conveyance | Armor |
| 30568 | Mastery Medallion of Divination | Armor |
| 30570 | Mastery Medallion of Earth | Armor |
| 30571 | Mastery Medallion of Fire | Armor |
| 30573 | Mastery Medallion of Force | Armor |
| 30574 | Mastery Medallion of Mental | Armor |
| 30575 | Mastery Medallion of Meta | Armor |
| 30576 | Mastery Medallion of Morph | Armor |
| 30577 | Mastery Medallion of Nature | Armor |
| 30578 | Mastery Medallion of Necromantic Black | Armor |
| 30579 | Mastery Medallion of Necromantic White | Armor |
| 30580 | Mastery Medallion of Phantasm | Armor |
| 30581 | Mastery Medallion of Summoning | Armor |
| 30582 | Mastery Medallion of Temporal | Armor |
| 30572 | Mastery Medallion of Water | Armor |
| 8160 | Medallion of Beauty | Armor |
| 30614 | Medallion of Silence | Armor |
| 8198 | Minute Platemail of Regeneration | Armor |
| 8072 | Mithril Chainmail | Armor |
| 8047 | Mithril Platemail | Armor |
| 8159 | Molochean Hand Amulet | Armor |
| 8225 | Mystic Chainmail | Armor |
| 8266 | Mystic Helmet | Armor |
| 8214 | Mystic Leather Armour | Armor |
| 8254 | Mystic Platemail | Armor |
| 8274 | Mystic Ring | Armor |
| 8236 | Mystic Robes | Armor |
| 8261 | Mystic Shield | Armor |
| 8244 | Mystic Traveler's Cloak | Armor |
| 30461 | Necklace of Queen K'na S'ea | Armor |
| 31194 | Negotiator's Ring | Armor |
| 30864 | Pelojian's Amulet | Armor |
| 30016 | Princess Aria's Amulet | Armor |
| 8220 | Qintarra Chainmail | Armor |
| 8148 | Regenerative Jacket | Armor |
| 30470 | Ring of Concealment | Armor |
| 31134 | Ring of Influence | Armor |
| 30936 | Ring of Poison Resistance | Armor |
| 8164 | Ring of Protection | Armor |
| 30473 | Ring of Silence | Armor |
| 30377 | Ring of Virility | Armor |
| 31178 | Robe of Fire Protection | Armor |
| 8206 | Serpentine Necklace | Armor |
| 8196 | Shadow Shield | Armor |
| 8074 | Shadowing Robes | Armor |
| 8195 | Shield of Force | Armor |
| 31201 | Silent Robes | Armor |
| 8228 | Small Arcane Chainmail | Armor |
| 8218 | Small Arcane Leather Armour | Armor |
| 8257 | Small Arcane Platemail | Armor |
| 8239 | Small Arcane Robes | Armor |
| 8247 | Small Arcane Traveler's Cloak | Armor |
| 8152 | Small Dragon Skin Leather | Armor |
| 8064 | Small Dread Armour | Armor |
| 8123 | Small Elite Plate | Armor |
| 8131 | Small Feather-Weight Chain | Armor |
| 8061 | Small Machined Platemail | Armor |
| 8080 | Small Mithril Chainmail | Armor |
| 8063 | Small Mithril Platemail | Armor |
| 8226 | Small Mystic Chainmail | Armor |
| 8215 | Small Mystic Leather Armour | Armor |
| 8255 | Small Mystic Platemail | Armor |
| 8237 | Small Mystic Robes | Armor |
| 8245 | Small Mystic Traveler's Cloak | Armor |
| 8149 | Small Regenerative Jacket | Armor |
| 8082 | Small Robe of the Chameleon | Armor |
| 31204 | Suit of Resistance | Armor |
| 30475 | The Haggle Master's Ring | Armor |
| 30031 | Theodore's Improved Leather Armour | Armor |
| 30682 | Trapmaker Spectacles | Armor |
| 8278 | Void Ring | Armor |
| 30880 | Void Ring | Armor |
| 8271 | Arcane Gauntlets | Gloves/gauntlets |
| 30897 | Fa'al Kin's Gauntlets | Gloves/gauntlets |
| 30776 | Mysterious Dwarven Gauntlets | Gloves/gauntlets |
| 8270 | Mystic Gauntlets | Gloves/gauntlets |
| 8277 | Vendigrothian War Gauntlets | Gloves/gauntlets |
| 14102 | Accelerator Gun | Weapon |
| 31203 | Almstead's Axe | Weapon |
| 30615 | Ancient Elven Bow | Weapon |
| 6137 | Arcane Axe | Weapon |
| 6151 | Arcane Bow | Weapon |
| 6125 | Arcane Dagger | Weapon |
| 6145 | Arcane Great Sword | Weapon |
| 6141 | Arcane Mace | Weapon |
| 6163 | Arcane Staff | Weapon |
| 6130 | Arcane Sword | Weapon |
| 30746 | Axe of Lost Time | Weapon |
| 6048 | Balanced Sword | Weapon |
| 6093 | Barbarian's Heavy Blade | Weapon |
| 6157 | Blade Launcher | Weapon |
| 14104 | Blade Launcher | Weapon |
| 30853 | Blade of Xerxes | Weapon |
| 31192 | Blessed Bow | Weapon |
| 31199 | Bow of Damage | Weapon |
| 30877 | Bow of Ecclesiastes | Weapon |
| 6100 | Bow of Terror | Weapon |
| 6049 | Bronwyck's Gun | Weapon |
| 31161 | Ceremonial Dagger | Weapon |
| 6156 | Charged Accelerator Gun | Weapon |
| 6096 | Compound Bow | Weapon |
| 14111 | Compound Bow | Weapon |
| 6078 | Crushing Hammer | Weapon |
| 31202 | Dagger of Pain | Weapon |
| 6055 | Dagger of Speed | Weapon |
| 31196 | Divining Staff | Weapon |
| 31210 | Dread Dagger | Weapon |
| 31207 | Dwarven Hammer | Weapon |
| 6039 | Elephant Gun | Weapon |
| 30899 | Fa'al Kin's Dagger | Weapon |
| 31211 | Fawn's Bow | Weapon |
| 6069 | Feather-Weight Axe | Weapon |
| 6120 | Filament Sword | Weapon |
| 6044 | Fine Revolver | Weapon |
| 31205 | Finely Honed Dagger | Weapon |
| 30476 | Firearm Master's Rifle | Weapon |
| 6041 | Flame Thrower | Weapon |
| 14099 | Flame Thrower (schematic name) | Weapon |
| 6155 | Grenade Launcher | Weapon |
| 14092 | Grenade Launcher (schematic name) | Weapon |
| 31078 | Gurloes Fine Steel Dagger | Weapon |
| 6118 | Hand Cannon | Weapon |
| 6079 | Inferno Hammer | Weapon |
| 6174 | Large Bore Vendigrothian Rifle | Weapon |
| 31185 | Lloyd's Hammer | Weapon |
| 31195 | Long Range Rifle | Weapon |
| 6105 | Looking Glass Rifle | Weapon |
| 30753 | Mace of the Damned | Weapon |
| 6114 | Mage's Staff | Weapon |
| 6106 | Marksman Rifle | Weapon |
| 14100 | Mechanized Gun | Weapon |
| 6104 | Mechanized Gun | Weapon |
| 30465 | Mithral knife of G'har | Weapon |
| 6136 | Mystic Axe | Weapon |
| 6150 | Mystic Bow | Weapon |
| 6124 | Mystic Dagger | Weapon |
| 6144 | Mystic Great Sword | Weapon |
| 6140 | Mystic Mace | Weapon |
| 6162 | Mystic Staff | Weapon |
| 6129 | Mystic Sword | Weapon |
| 6169 | Mystical Chakram | Weapon |
| 30020 | Poisoned Sword | Weapon |
| 14123 | Pyrotechnic Axe | Weapon |
| 6133 | Pyrotechnic Axe | Weapon |
| 6146 | Pyrotechnic Bow | Weapon |
| 14088 | Pyrotechnic Bow | Weapon |
| 14103 | Pyrotechnic Gun | Weapon |
| 6158 | Pyrotechnic Gun | Weapon |
| 6070 | Reaper's Axe | Weapon |
| 6152 | Rifled Cannon | Weapon |
| 14124 | Rifled Cannon | Weapon |
| 31208 | Righteous Staff | Weapon |
| 30368 | Schreck's Multi-Barreled Pistol | Weapon |
| 6113 | Shaman's Staff | Weapon |
| 31198 | Shocking Dagger | Weapon |
| 30939 | Staff of Air | Weapon |
| 30937 | Staff of Conveyance | Weapon |
| 30938 | Staff of Divination | Weapon |
| 30940 | Staff of Earth | Weapon |
| 30948 | Staff of Evil Necromancy | Weapon |
| 30941 | Staff of Fire | Weapon |
| 30943 | Staff of Force | Weapon |
| 30949 | Staff of Good Necromancy | Weapon |
| 30466 | Staff of K'an T'au | Weapon |
| 30944 | Staff of Mental | Weapon |
| 30945 | Staff of Meta | Weapon |
| 30946 | Staff of Morph | Weapon |
| 30947 | Staff of Nature | Weapon |
| 30950 | Staff of Phantasm | Weapon |
| 30679 | Staff of Restoration | Weapon |
| 30951 | Staff of Summoning | Weapon |
| 30952 | Staff of Temporal | Weapon |
| 30942 | Staff of Water | Weapon |
| 6065 | Stillwater Blade | Weapon |
| 6094 | Sword of Air | Weapon |
| 30075 | Sword of Mannox | Weapon |
| 30855 | Sword of Pel Dar | Weapon |
| 6095 | Sword of Sickness | Weapon |
| 30375 | Sword of the Derian Ka | Weapon |
| 31189 | Tempered Sword | Weapon |
| 6154 | Tesla Gun | Weapon |
| 14085 | Tesla Gun | Weapon |
| 30993 | The Crooked Staff | Weapon |
| 31004 | The Falling Hammer | Weapon |
| 6172 | Void Sword | Weapon |
| 31187 | Witch's Dagger | Weapon |

### Legendary (17)

| ID | Name | Kind |
|---|---|---|
| 30474 | Amulet of K'an-el | Armor |
| 30967 | Amulet of N'Tala | Armor |
| 31174 | Iron Clan Armor | Armor |
| 8174 | Enchanted War Boots | Armor |
| 30818 | Nature's Wrath Helm | Armor |
| 31212 | Screaming Shield | Armor |
| 31206 | Tempered Shield | Armor |
| 6171 | Aerial Decapitator | Weapon |
| 6170 | Azram's Star | Weapon |
| 6173 | Droch's Warbringer | Weapon |
| 31099 | Ellumyn's Bow | Weapon |
| 30050 | Harrow | Weapon |
| 31175 | Iron Clan Hammer | Weapon |
| 31188 | Sharp Shooter's Pistol | Weapon |
| 30190 | Staff of Xoranth | Weapon |
| 30022 | Sword of Baltar | Weapon |
| 31032 | The Bangellian Scourge | Weapon |

### Divine (2)

| ID | Name | Kind |
|---|---|---|
| 30924 | Kryggird's Falchion | Weapon |
| 30913 | Torian Kel's Ancestral Sword | Weapon |
