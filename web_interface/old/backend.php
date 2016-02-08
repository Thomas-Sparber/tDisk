<?php

require_once("config/config.php");
//require_once("login.php");

if(!isset($_GET["request"]))
{
	return;
}

$result = "Unknown Error";
switch($_GET["request"])
{
case "list_tdisks":
	$result = list_tdisks();
	break;
case "get_tdisk_sectors":
	$result = get_tdisk_sectors($_GET["disk"]);
	break;
case "get_tdisk_device_information":
	$result = get_tdisk_device_information($_GET["disk"]);
	break;
}

echo json_encode($result);
return;

function list_tdisks()
{
	$disks = array();
	if($handle = opendir('/dev'))
	{
		while(false !== ($entry = readdir($handle)))
		{
		    if(substr($entry,0,2) == "td" && $entry != "td-control")
			{
				$disks[] = $entry;
			}
		}

		closedir($handle);
	}

	return $disks;
}

function get_tdisk_sectors($disk)
{
	//Get tDisk sector information
	$ret = 0;
	$out = array();
	echo exec($GLOBALS["SETTINGS"]["frontend"] . " get_all_sector_indices /dev/$disk", $out, $ret);

	$sectors = array();
	$min_access = PHP_INT_MAX;
	$max_access = 0;
	$logical_sector = 0;
	$sector = array("logical_sector" => $logical_sector);
	foreach($out as $var)
	{
		if(trim($var) == "")
		{
			if(!isset($sector["disk"]))continue;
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
			$var = explode("=", $var, 2);
			if(count($var) < 2)continue;
			$sector[strtolower(trim($var[0]))] = intval(trim($var[1]));
		}
	}

	return array
	(
		"min_access" => $min_access,
		"max_access" => $max_access,
		"sectors" => $sectors
	);
}

function get_tdisk_device_information($disk)
{
	$ret = 0;
	$out = array();
	$devices = array();
	$devices_count = exec($GLOBALS["SETTINGS"]["frontend"] . " get_internal_devices_count /dev/$disk", $out, $ret);
	for($i = 0; $i < $devices_count; $i++)
	{
		$out = array();
		exec($GLOBALS["SETTINGS"]["frontend"] . " get_device_info /dev/$disk " . ($i+1), $out, $ret);
		$device = array();
		foreach($out as $var)
		{
			$var = explode("=", $var, 2);
			if(count($var) < 2)continue;
			$device[strtolower(trim($var[0]))] = trim($var[1]);
		}
		$devices[] = $device;
	}

	return $devices;
}

$disk = "/dev/td0";
if(isset($_GET["disk"]))$disk = $_GET["disk"];

//Get tDisk sector information
$ret = 0;
$out = array();
exec($GLOBALS["SETTINGS"]["frontend"] . " get_all_sector_indices $disk", $out, $ret);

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
		$var = explode("=", $var, 2);
		$sector[strtolower(trim($var[0]))] = intval(trim($var[1]));
	}
}

//Get tdisk internal devices information
$devices = array();
$devices_count = exec($GLOBALS["SETTINGS"]["frontend"] . " get_internal_devices_count $disk", $out, $ret);
for($i = 0; $i < $devices_count; $i++)
{
	$out = array();
	exec($GLOBALS["SETTINGS"]["frontend"] . " get_device_info $disk " . ($i+1), $out, $ret);
	$device = array();
	foreach($out as $var)
	{
		$var = explode("=", $var, 2);
		if(count($var) < 2)continue;
		$device[strtolower(trim($var[0]))] = intval(trim($var[1]));
	}
	$devices[] = $device;
}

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
		.internal_device {
			display: inline-block;
			margin-right: 20px;
		}
		.internal_device th {
			text-align: left;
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

		<h2>Internal devices</h2>
		<?php
		foreach($devices as $device)
		{
			$color = $colors["Disk ".($device["disk"])];
			echo "<table class=\"internal_device\" style=\"border: 10px solid rgb(" . $color["r"] . "," . $color["g"] . "," . $color["b"] . ")\">";
			foreach($device as $key => $value)
			{
				if(substr($key, 0, 3) == "mod")continue;
				$key = str_replace("_", " ", $key);
				$key[0] = strtoupper($key[0]);
				echo "<tr><th>$key</th><td>$value</td></tr>";
			}
			echo "</table>";
		}
		?>
	</body>
</html>
