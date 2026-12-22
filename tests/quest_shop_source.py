"""Source-derived, reviewed bound-silver shop rules for local QA objectives.

Only known script content is permitted. A new script or a changed shop type,
price schedule, reputation/coupon/limit requirement must be reviewed before
it can become an executable capability. No actual role/DB input is read.
"""
from pathlib import Path
import hashlib
import xml.etree.ElementTree as ET

# Lua_NPCDialog.AddSelection(id) uses the negative key on the wire.
# DaiLaoBach OnSelection(31) opens the bound-silver food tab.
REVIEWED_SHOP_SCRIPTS={
    '270cd1908bb71d9a87d2171584e8d1c8246da0b129807fd314a136c72531ac70':
        (-31,'<color=yellow>[Bạc khóa]</color>Thực phẩm',201),
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def rules_for(bundle, folder, map_id, tasks):
    root=Path(bundle).resolve()/'resources'; config=root/'Config/Config'
    tasks=[t for t in tasks if t.get('TargetType')=='3']
    if not tasks:return []
    npcs_file=Path(folder).resolve()/'npcs.xml'; scripts_file=root/'LuaScripts/ScriptIndex.xml'
    tabs_file=config/'KT_Shop/ShopTab.xml'; offers_file=config/'KT_Shop/ShopItem.xml'
    # This reviewed shop sells food/medicine. Don't search stale backup XMLs.
    items_file=config/'KT_Item/Other/medicine.xml'
    npcs={int(n['Code']):n for n in (x.attrib for x in ET.parse(npcs_file).iter('NPC'))}
    scripts={int(s.attrib['ID']):s.attrib['Dir'] for s in ET.parse(scripts_file).iter('Script')}
    tabs={int(x.attrib['ShopID']):x for x in ET.parse(tabs_file).iter('ShopTab')}
    offers={int(x.attrib['ID']):x.attrib for x in ET.parse(offers_file).iter('ShopItem')}
    items={int(x.attrib['ItemID']):x.attrib for x in ET.parse(items_file).iter('ItemData')}
    result={}
    for t in tasks:
        if not t.get('PropsName','').isdigit():continue
        item=int(t['PropsName']); npc=int(t['TargetNPC']); n=npcs.get(npc); meta=items.get(item)
        if not n or not meta:continue
        relative=scripts.get(int(n.get('ScriptID','-1')))
        if not relative:continue
        lua_root=(root/'LuaScripts').resolve(); script=(lua_root/relative).resolve()
        if not script.is_relative_to(lua_root) or not script.is_file():continue
        review=REVIEWED_SHOP_SCRIPTS.get(digest(script))
        if not review:continue
        choice,label,tab_id=review;tab=tabs.get(tab_id)
        if tab is None or tab.get('MoneyType')!='0' or tab.get('Discount')!='0' or tab.get('TimeSaleStart') or tab.get('TimeSaleEnd'):continue
        rows=[offers.get(int(x.text),{}) for x in tab.findall('ShopItem')]
        matching=[x for x in rows if x.get('ItemID')==str(item)]
        if len(matching)!=1:continue
        offer=matching[0]
        restrictions=('ReputeDBID','OfficialLevel','Honor','Expiry','TongFund','GoodsIndex','GoodsPrice','LimitType','LimitValue')
        if any(offer.get(k)!='-1' for k in restrictions):continue
        price=int(meta.get('Price','0'))
        if price<=0 or price>2147483647:continue
        sources={x.relative_to(root).as_posix():digest(x) for x in (npcs_file,scripts_file,tabs_file,offers_file,items_file,script)}
        manifest=''.join(f'{v}  {k}\n' for k,v in sorted(sources.items()))
        rule={'map':map_id,'npc':npc,'item':item,'offer':int(offer['ID']),'tab':tab_id,'choice':choice,
              'price':price,'label':label,'config_sha':hashlib.sha256(manifest.encode()).hexdigest(),'sources':sources}
        result[(map_id,npc,item)]=rule
    return list(result.values())


# DaiLaoBach OnSelection: 31 opens tab 201 (bound silver), 32 opens tab 21 (silver).
# Wire choice is the negative selection; currency is ShopTab.MoneyType.
REVIEWED_FOOD_SHOP_SCRIPTS={
    '270cd1908bb71d9a87d2171584e8d1c8246da0b129807fd314a136c72531ac70':
        ((-31,'<color=yellow>[Bạc khóa]</color>Thực phẩm',201,0),(-32,'Thực phẩm',21,1)),
}


def food_shop_rules(bundle, folder, map_id, npc, items):
    """Reviewed tavern offers for restocking the explicitly selected foods.

    Every (item, currency) must come from a reviewed script, a tab whose
    MoneyType matches, no discount/time sale, one unrestricted offer and a
    positive source price. Anything else fails closed.
    """
    root=Path(bundle).resolve()/'resources'; config=root/'Config/Config'
    npcs_file=Path(folder).resolve()/'npcs.xml'; scripts_file=root/'LuaScripts/ScriptIndex.xml'
    tabs_file=config/'KT_Shop/ShopTab.xml'; offers_file=config/'KT_Shop/ShopItem.xml'
    items_file=config/'KT_Item/Other/medicine.xml'
    npcs=[n for n in (x.attrib for x in ET.parse(npcs_file).iter('NPC')) if n.get('Code')==str(npc)]
    if not npcs:raise RuntimeError('food shop NPC absent from reviewed map')
    scripts={int(s.attrib['ID']):s.attrib['Dir'] for s in ET.parse(scripts_file).iter('Script')}
    relative=scripts.get(int(npcs[0].get('ScriptID','-1')))
    lua_root=(root/'LuaScripts').resolve()
    script=(lua_root/relative).resolve() if relative else None
    if not script or not script.is_relative_to(lua_root) or not script.is_file():raise RuntimeError('food shop script missing')
    review=REVIEWED_FOOD_SHOP_SCRIPTS.get(digest(script))
    if not review:raise RuntimeError('food shop script not reviewed')
    tabs={int(x.attrib['ShopID']):x for x in ET.parse(tabs_file).iter('ShopTab')}
    offers={int(x.attrib['ID']):x.attrib for x in ET.parse(offers_file).iter('ShopItem')}
    catalog={int(x.attrib['ItemID']):x.attrib for x in ET.parse(items_file).iter('ItemData')}
    sources={x.relative_to(root).as_posix():digest(x) for x in (npcs_file,scripts_file,tabs_file,offers_file,items_file,script)}
    config_sha=hashlib.sha256(''.join(f'{v}  {k}\n' for k,v in sorted(sources.items())).encode()).hexdigest()
    restrictions=('ReputeDBID','OfficialLevel','Honor','Expiry','TongFund','GoodsIndex','GoodsPrice','LimitType','LimitValue')
    rules=[]
    for item in items:
        meta=catalog.get(item)
        if not meta:raise RuntimeError('selected food absent from source catalog')
        price=int(meta.get('Price','0'))
        if not 0<price<=2147483647:raise RuntimeError('food source price invalid')
        for choice,label,tab_id,currency in review:
            tab=tabs.get(tab_id)
            if tab is None or tab.get('MoneyType')!=str(currency) or tab.get('Discount')!='0' or tab.get('TimeSaleStart') or tab.get('TimeSaleEnd'):
                raise RuntimeError('food shop tab not reviewed')
            matching=[o for o in (offers.get(int(x.text),{}) for x in tab.findall('ShopItem')) if o.get('ItemID')==str(item)]
            if len(matching)!=1 or any(matching[0].get(k)!='-1' for k in restrictions):
                raise RuntimeError('food shop offer missing, ambiguous or restricted')
            rules.append({'map':map_id,'npc':npc,'item':item,'offer':int(matching[0]['ID']),'tab':tab_id,'choice':choice,
                          'price':price,'currency':currency,'label':label,'config_sha':config_sha,'sources':sources})
    return rules
