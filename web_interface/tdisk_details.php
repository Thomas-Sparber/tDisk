<?php

require_once("config/config.php");

$disk = "/dev/td0";
if(isset($_GET["disk"]))$disk = $_GET["disk"];

$ret = 0;
$out = array();
$max_sectors = exec($GLOBALS["SETTINGS"]["frontend"] . " get_all_sector_indices $disk", $out, $ret);

$sectors = array();
$min_access = PHP_INT_MAX;
$max_access = 0;
$logical_sector = 0;
$sector = array("logical_sector" => $logical_sector);
foreach($out as $var)
{
	if(trim($var) == "")
	{
		if($sector["disk"] != 0)
		{
			if($sector["access_count"] < $min_access)$min_access = $sector["access_count"];
			if($sector["access_count"] > $max_access)$max_access = $sector["access_count"];
		}
		$sectors[] = $sector;
		$logical_sector++;
		$sector = array("logical_sector" => $logical_sector);
	}
	else
	{
		$var = explode(":", $var, 2);
		$sector[strtolower($var[0])] = intval($var[1]);
	}
}
if($sector["disk"] != 0)
{
	if($sector["access_count"] < $min_access)$min_access = $sector["access_count"];
	if($sector["access_count"] > $max_access)$max_access = $sector["access_count"];
}
$sectors[] = $sector;

?>

<html>
	<head>
		<title>Disk details</title>
		<style>
		.disk {
			border: 1px solid black;
			height: 60px;
		}
		.disk div {
			display: inline-block;
			height: 100%;
		}
		.legend-color {
			display: inline-block;
			width: 14px;
			height: 14px;
		}
		</style>
	</head>
	<body>
		<h2>Disk access count</h2>
		<div class="disk">
			<?php
			foreach($sectors as $sector)
			{
				if($sector["disk"] == 0)
				{
					$r = 128;
					$g = 128;
					$b = 128;
				}
				else
				{
					$percent = ($sector["access_count"]-$min_access) / ($max_access-$min_access);
					$r = intval($percent*255);
					$g = 0;
					$b = 0;
				}
				echo "<div style=\"width:" . 100.0/count($sectors) . "%; background-color: rgb($r, $g, $b)\"></div>";
			}
			?>
		</div>
		<p><div class="legend-color" style="background-color: #000000"></div> <?php echo $min_access; ?></p>
		<p><div class="legend-color" style="background-color: #FF0000"></div> <?php echo $max_access; ?></p>

		<h2>Sector distribution</h2>
		<div class="disk">
			<?php
			$colors = array();
			foreach($sectors as $sector)
			{
				if($sector["disk"] == 0)
				{
					$r = 128;
					$g = 128;
					$b = 128;
				}
				else
				{
					if(!isset($colors["Disk ".$sector["disk"]]))$colors["Disk ".$sector["disk"]] = array("r" => rand(0,255), "g" => rand(0,255), "b" => rand(0,255));
					$r = $colors["Disk ".$sector["disk"]]["r"];
					$g = $colors["Disk ".$sector["disk"]]["g"];
					$b = $colors["Disk ".$sector["disk"]]["b"];
				}
				echo "<div style=\"width:" . 100.0/count($sectors) . "%; background-color: rgb($r, $g, $b)\"></div>";
			}
			?>
		</div>
		<?php
		foreach($colors as $disk => $color)
		{
			echo "<p><div class=\"legend-color\" style=\"background-color: rgb(" . $color["r"] . "," . $color["g"] . "," . $color["b"] . ")\"></div>$disk</p>";
		}
		?>
	</body>
</html>
