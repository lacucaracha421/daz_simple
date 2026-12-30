$ErrorActionPreference='Stop'
$base='C:\Program Files\DAZ 3D\DAZStudio6\resources\layouts\City Limits Lite.dsx'
[xml]$doc=Get-Content -LiteralPath $base -Raw
$layout=$doc.DAZStudioLayout.Layout
foreach($x in @($layout.PaneGroup)){if($x.Location -ne 'Center'){[void]$layout.RemoveChild($x)}}
foreach($x in @($layout.PaneGroup.Pane)){if($x.Class -ne 'DzViewportMgrPane'){[void]$layout.PaneGroup.RemoveChild($x)}}
foreach($x in @($layout.SelectNodes('Pane|ToolBar'))){if($x.Class -ne 'DzViewportMgrPane'){[void]$layout.RemoveChild($x)}}
foreach ($v in @($layout.Viewports.View)) {
 $v.SetAttribute('BGColor','#303843'); $v.SetAttribute('ShowAspect','no'); $v.SetAttribute('ShowAxes','no')
 $v.SetAttribute('FloorStyle','NoFloor'); $v.SetAttribute('ShadeStyle','Textured')
}
$doc.Save("$PSScriptRoot\bridge\Studio.dsx")
