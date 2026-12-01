// Sensor bracket for NJK-5002C (M12) on a NEMA17 motor
// Bolts to the motor face with 4 x M3 screws (31 mm spacing).
// Front plate holds the sensor pointing back at the magnet disc.
// Sensor hole is 11 mm off center, same radius as the magnet.
// Print lying on its side (on one pillar), no supports.
$fn = 96;

plate_x    = 54;    // width across pillars
plate_y    = 48;
plate_t    = 4;
inner_z    = 30;    // motor face to inside of front plate
pillar_t   = 4;
pillar_y   = 30;
nema_hole  = 31;    // NEMA17 hole spacing
m3_d       = 3.4;
boss_d     = 23;    // clearance for motor pilot boss and shaft
sensor_d   = 12.4;  // M12 clearance
sensor_off = 11;    // matches magnet_offset in magnet_holder.scad
view_d     = 8;     // center hole, shaft clearance

total_z = inner_z + plate_t;

difference() {
  union() {
    // base plate on motor face
    translate([-plate_x/2, -plate_y/2, 0]) cube([plate_x, plate_y, plate_t]);
    // front plate
    translate([-plate_x/2, -plate_y/2, inner_z]) cube([plate_x, plate_y, plate_t]);
    // two pillars, outside the 42 mm disc
    for (s = [-1, 1])
      translate([s > 0 ? plate_x/2 - pillar_t : -plate_x/2, -pillar_y/2, 0])
        cube([pillar_t, pillar_y, total_z]);
  }
  // NEMA17 screw holes
  for (x = [-1, 1], y = [-1, 1])
    translate([x * nema_hole/2, y * nema_hole/2, -1]) cylinder(d = m3_d, h = plate_t + 2);
  // pilot boss clearance
  translate([0, 0, -1]) cylinder(d = boss_d, h = plate_t + 2);
  // sensor hole
  translate([0, sensor_off, inner_z - 1]) cylinder(d = sensor_d, h = plate_t + 2);
  // center hole in front plate
  translate([0, 0, inner_z - 1]) cylinder(d = view_d, h = plate_t + 2);
}
